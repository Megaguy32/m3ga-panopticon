//! Takes in directory listings on a thread of its own.
//!
//! The folder scanners deliver tens of thousands of listings when a tree like the
//! home folder loads. A collector thread owns everything known about them: it
//! takes each in, asks at once for the subfolders it reveals, notes which
//! folders changed, and publishes a snapshot. The GUI thread never waits on it:
//! it sends what it wants as messages, and reads the latest snapshot, which,
//! the listings being a persistent map, costs a few reference counts whatever
//! their number.
//!
//! Tests list on the spot instead ("blocking"): the same state then lives on
//! the GUI thread and takes the same messages.

use std::collections::HashSet;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex, Weak};
use std::time::{Duration, Instant};

const PUBLISH_EVERY: Duration = Duration::from_millis(16);

use crate::builder::Dirty;
use crate::model::join;
use crate::scan::{list_directory, Listing, ScanResult, Scanner};

/// Which folders a finished listing leads on to: those below the prime folder,
/// when the overview shows subfolders
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Descend {
    pub root: String,
    pub show_hidden: bool,
}

/// What the collector is told
pub enum Msg {
    /// A scanner's result
    Found(ScanResult),
    /// List these folders, once per load
    List {
        dirs: Vec<String>,
        descend: Option<Descend>,
        seq: u64,
    },
    /// A new load: what was asked for and found earlier no longer count
    Invalidate {
        generation: u64,
        seq: u64,
    },
    /// Kept current by the file watcher from now on: never read again
    Fresh {
        dirs: Vec<String>,
        seq: u64,
    },
    /// The watcher saw `dir` change (or go): read it again when wanted
    Changed {
        dir: String,
        gone: bool,
        seq: u64,
    },
    ClearFresh {
        seq: u64,
    },
    /// Something else the builds depend on changed
    Touch {
        seq: u64,
    },
    /// An old snapshot, to be freed on the collector's thread
    Discard(Box<dyn Send>),
}

/// What the GUI thread reads
#[derive(Clone, Default)]
pub struct Snapshot {
    pub listings: im::HashMap<Arc<str>, Arc<Listing>>,
    /// Asked for and not completely listed yet
    pub loading: im::HashSet<Arc<str>>,
    /// Bumped whenever a listing changes
    pub epoch: u64,
    /// The last message taken into account
    pub seq: u64,
}

/// Everything known about the listings: the collector's alone
#[derive(Default)]
struct State {
    snap: Snapshot,
    requested: HashSet<String>,
    fresh: HashSet<String>,
    generation: u64,
    descend: Option<Descend>,
}

/// What taking in some messages calls for
#[derive(Default)]
struct Effects {
    to_list: Vec<String>,
    dirty: Vec<String>,
    changed: bool,
}

impl State {
    fn apply(&mut self, msg: Msg, fx: &mut Effects) {
        match msg {
            Msg::Found(result) => self.found(result, fx),
            Msg::List { dirs, descend, seq } => {
                self.descend = descend;
                self.claim(dirs, fx);
                self.seen(seq, fx);
            }
            Msg::Invalidate { generation, seq } => {
                self.generation = generation;
                self.requested.clear();
                self.snap.loading = im::HashSet::new();
                self.seen(seq, fx);
            }
            Msg::Fresh { dirs, seq } => {
                self.fresh.extend(dirs);
                self.seen(seq, fx);
            }
            Msg::Changed { dir, gone, seq } => {
                self.fresh.remove(&dir);
                self.requested.remove(&dir);
                if gone && self.snap.listings.remove(dir.as_str()).is_some() {
                    self.snap.epoch += 1;
                }
                fx.dirty.push(dir);
                self.seen(seq, fx);
            }
            Msg::ClearFresh { seq } => {
                self.fresh.clear();
                self.seen(seq, fx);
            }
            Msg::Touch { seq } => {
                self.snap.epoch += 1;
                self.seen(seq, fx);
            }
            Msg::Discard(old) => drop(old),
        }
    }

    fn seen(&mut self, seq: u64, fx: &mut Effects) {
        self.snap.seq = self.snap.seq.max(seq);
        fx.changed = true;
    }

    fn claim(&mut self, dirs: Vec<String>, fx: &mut Effects) {
        for dir in dirs {
            if self.fresh.contains(&dir) || self.requested.contains(&dir) {
                continue;
            }
            self.requested.insert(dir.clone());
            self.snap.loading.insert(dir.as_str().into());
            fx.to_list.push(dir);
            fx.changed = true;
        }
    }

    fn found(&mut self, result: ScanResult, fx: &mut Effects) {
        if result.generation != self.generation {
            return;
        }
        let known = self.snap.listings.get(result.path.as_str());
        // A partial listing never replaces a fuller one from an earlier load
        let shrinks =
            !result.done && known.is_some_and(|k| k.photos.len() > result.listing.photos.len());
        if !shrinks && known.map(|k| k.as_ref()) != Some(&result.listing) {
            if result.done {
                if let Some(d) = self
                    .descend
                    .as_ref()
                    .filter(|d| Path::new(&result.path).starts_with(&d.root))
                {
                    let below: Vec<String> = result
                        .listing
                        .subdirs
                        .iter()
                        .filter(|name| d.show_hidden || !name.starts_with('.'))
                        .map(|name| join(&result.path, name))
                        .collect();
                    self.claim(below, fx);
                }
            }
            fx.dirty.push(result.path.clone());
            self.snap
                .listings
                .insert(result.path.as_str().into(), Arc::new(result.listing));
            self.snap.epoch += 1;
            fx.changed = true;
        }
        if result.done && self.snap.loading.remove(result.path.as_str()).is_some() {
            fx.changed = true;
        }
    }
}

/// The collector thread and what the GUI thread uses to talk to it
struct Threaded {
    tx: Sender<Msg>,
    scanner: Arc<Scanner>,
}

/// The GUI thread's side
#[derive(Default)]
pub struct Intake {
    /// Published by the collector; replaced, never changed in place
    latest: Arc<Mutex<Arc<Snapshot>>>,
    /// Set whenever a new snapshot is published
    news: Arc<AtomicBool>,
    thread: Option<Threaded>,
    /// The state itself, when listing on the spot (tests)
    local: State,
    seq: u64,
    generation: u64,
}

impl Intake {
    /// The latest snapshot, and whether it is new since the last call
    pub fn snapshot(&self, blocking: bool) -> (Snapshot, bool) {
        if blocking {
            return (self.local.snap.clone(), true);
        }
        let news = self.news.swap(false, Ordering::AcqRel);
        let snap = Snapshot::clone(&self.latest.lock().unwrap_or_else(|e| e.into_inner()));
        (snap, news)
    }

    /// Messages sent that the latest snapshot does not reflect yet
    pub fn in_flight(&self, snap: &Snapshot) -> bool {
        snap.seq < self.seq
    }

    pub fn next_seq(&mut self) -> u64 {
        self.seq += 1;
        self.seq
    }

    /// Frees `old` off this thread (when there is a collector)
    pub fn discard<T: Send + 'static>(&self, old: T, blocking: bool) {
        match &self.thread {
            Some(t) if !blocking => {
                let _ = t.tx.send(Msg::Discard(Box::new(old)));
            }
            _ => drop(old),
        }
    }

    /// Starts a new load
    pub fn invalidate(&mut self, blocking: bool, exts: &HashSet<String>, dirty: &Dirty) {
        self.generation += 1;
        let (generation, seq) = (self.generation, self.next_seq());
        self.send(Msg::Invalidate { generation, seq }, blocking, exts, dirty);
    }

    /// Tells the collector, or, when listing on the spot, acts at once
    pub fn send(&mut self, msg: Msg, blocking: bool, exts: &HashSet<String>, dirty: &Dirty) {
        if blocking {
            self.apply_locally(msg, exts, dirty);
            return;
        }
        if let Msg::Invalidate { generation, .. } = &msg {
            // Drops what is queued for earlier loads at once
            if let Some(t) = &self.thread {
                t.scanner.start_generation(*generation);
            }
        }
        let generation = self.generation;
        let thread = self.thread.get_or_insert_with(|| {
            let thread = start(&self.latest, &self.news, exts, dirty);
            thread.scanner.start_generation(generation);
            thread
        });
        let _ = thread.tx.send(msg);
    }

    fn apply_locally(&mut self, msg: Msg, exts: &HashSet<String>, dirty: &Dirty) {
        let mut queue = vec![msg];
        while let Some(msg) = queue.pop() {
            let mut fx = Effects::default();
            self.local.apply(msg, &mut fx);
            dirty
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .extend(fx.dirty);
            for dir in fx.to_list {
                let listing = list_directory(Path::new(&dir), exts, |_| true);
                let generation = self.local.generation;
                queue.push(Msg::Found(ScanResult {
                    path: dir,
                    generation,
                    listing,
                    done: true,
                }));
            }
        }
    }
}

fn start(
    latest: &Arc<Mutex<Arc<Snapshot>>>,
    news: &Arc<AtomicBool>,
    exts: &HashSet<String>,
    dirty: &Dirty,
) -> Threaded {
    let (tx, rx) = channel::<Msg>();
    let found = tx.clone();
    let scanner = Arc::new(Scanner::new(exts.clone(), move |result| {
        found.send(Msg::Found(result)).is_ok()
    }));
    let collector = Collector {
        latest: Arc::downgrade(latest),
        news: Arc::clone(news),
        scanner: Arc::downgrade(&scanner),
        dirty: Arc::clone(dirty),
        state: State::default(),
    };
    if let Err(error) = std::thread::Builder::new()
        .name("pano-intake".into())
        .spawn(move || collector.run(rx))
    {
        eprintln!("could not start the listing collector: {error}");
    }
    Threaded { tx, scanner }
}

struct Collector {
    latest: Weak<Mutex<Arc<Snapshot>>>,
    news: Arc<AtomicBool>,
    scanner: Weak<Scanner>,
    dirty: Dirty,
    state: State,
}

impl Collector {
    fn run(mut self, rx: Receiver<Msg>) {
        crate::priority::give_way(crate::priority::TAKING_IN);
        // While results pour in, a snapshot is published once a frame: each one
        // makes the next changes copy the parts of the map they touch
        let mut published = Instant::now();
        let mut unpublished = false;
        loop {
            let wait = if unpublished {
                PUBLISH_EVERY.saturating_sub(published.elapsed())
            } else {
                Duration::from_secs(1)
            };
            let first = match rx.recv_timeout(wait) {
                Ok(msg) => msg,
                // Ends with the application's core
                Err(RecvTimeoutError::Timeout) if unpublished => {
                    if !self.publish() {
                        return;
                    }
                    published = Instant::now();
                    unpublished = false;
                    continue;
                }
                Err(RecvTimeoutError::Timeout) if self.latest.strong_count() > 0 => continue,
                Err(_) => return,
            };
            // Whatever has queued up meanwhile is taken in together, and published once
            let mut fx = Effects::default();
            let mut next = Some(first);
            let mut taken = 0;
            while let Some(msg) = next {
                self.state.apply(msg, &mut fx);
                taken += 1;
                next = if taken < 512 {
                    rx.try_recv().ok()
                } else {
                    None
                };
            }
            if !fx.dirty.is_empty() {
                self.dirty
                    .lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .extend(fx.dirty);
            }
            if !fx.to_list.is_empty() {
                if let Some(scanner) = self.scanner.upgrade() {
                    scanner.queue_folders(fx.to_list, self.state.generation);
                }
            }
            unpublished |= fx.changed;
            if unpublished && published.elapsed() >= PUBLISH_EVERY {
                if !self.publish() {
                    return;
                }
                published = Instant::now();
                unpublished = false;
            }
        }
    }

    /// Hands the GUI thread a snapshot and wakes it; false once it is gone
    fn publish(&self) -> bool {
        let Some(latest) = self.latest.upgrade() else {
            return false;
        };
        let snap = Arc::new(self.state.snap.clone());
        // The one it replaces is dropped here, on this thread
        let old = std::mem::replace(&mut *latest.lock().unwrap_or_else(|e| e.into_inner()), snap);
        drop(old);
        self.news.store(true, Ordering::Release);
        crate::scan_notifier::wake();
        true
    }
}
