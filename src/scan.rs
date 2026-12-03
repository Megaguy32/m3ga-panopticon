//! Directory listing, on worker threads so that big or network folders never
//! block the interface. Partial results are delivered while a listing runs.

use std::collections::{HashSet, VecDeque};
use std::fs;
use std::path::Path;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Condvar, Mutex};
use std::thread;
use std::time::{Duration, Instant};

use crate::core::natural_cmp;

const WORKERS: usize = 4;
const PARTIAL_EVERY: Duration = Duration::from_millis(200);

/// The entries of one directory that matter to the app, naturally sorted.
/// Hidden entries are included; the views filter them.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Listing {
    pub photos: Vec<String>,
    pub subdirs: Vec<String>,
}

pub struct ScanResult {
    pub path: String,
    pub generation: u64,
    pub listing: Listing,
    pub done: bool,
}

/// Reads a directory. `progress` receives what is known so far every so often and
/// returns false to abandon the listing. Uses the entry type reported by the
/// directory itself, so no file needs to be stat-ed (only symlinks are).
pub fn list_directory(
    dir: &Path,
    exts: &HashSet<String>,
    mut progress: impl FnMut(&Listing) -> bool,
) -> Listing {
    let mut listing = Listing::default();
    let sort = |l: &mut Listing| {
        l.photos.sort_by(|a, b| natural_cmp(a, b));
        l.subdirs.sort_by(|a, b| natural_cmp(a, b));
    };
    let Ok(entries) = fs::read_dir(dir) else {
        return listing;
    };
    let mut reported = Instant::now();
    for entry in entries.flatten() {
        let Ok(kind) = entry.file_type() else {
            continue;
        };
        let name = entry.file_name().to_string_lossy().to_string();
        if kind.is_dir() {
            listing.subdirs.push(name);
        } else {
            let is_image = Path::new(&name)
                .extension()
                .and_then(|e| e.to_str())
                .is_some_and(|e| exts.contains(&e.to_ascii_lowercase()));
            // Symlinked folders are not followed, which also rules out cycles.
            if is_image && (kind.is_file() || entry.path().is_file()) {
                listing.photos.push(name);
            }
        }
        if reported.elapsed() >= PARTIAL_EVERY {
            reported = Instant::now();
            sort(&mut listing);
            if !progress(&listing) {
                return listing;
            }
        }
    }
    sort(&mut listing);
    listing
}

struct Queue {
    jobs: Mutex<VecDeque<(String, u64)>>,
    ready: Condvar,
    /// Jobs of an older generation are no longer wanted.
    generation: AtomicU64,
}

pub struct Scanner {
    queue: Arc<Queue>,
}

impl Scanner {
    /// Starts the workers; each result is handed to `deliver`, which returns
    /// false once results are no longer wanted at all
    pub fn new(
        exts: HashSet<String>,
        deliver: impl Fn(ScanResult) -> bool + Send + Sync + 'static,
    ) -> Self {
        let queue = Arc::new(Queue {
            jobs: Mutex::new(VecDeque::new()),
            ready: Condvar::new(),
            generation: AtomicU64::new(0),
        });
        let deliver = Arc::new(deliver);
        let exts = Arc::new(exts);
        for _ in 0..WORKERS {
            let queue = Arc::clone(&queue);
            let exts = Arc::clone(&exts);
            let deliver = Arc::clone(&deliver);
            // Workers are detached: one stuck on a dead network share must not
            // keep the application from quitting.
            let spawned = thread::Builder::new()
                .name("pano-scan".into())
                .spawn(move || {
                    crate::priority::give_way(crate::priority::SCANNING);
                    loop {
                        let (path, generation) = {
                            let Ok(mut jobs) = queue.jobs.lock() else {
                                return;
                            };
                            loop {
                                if let Some(job) = jobs.pop_front() {
                                    break job;
                                }
                                let Ok(woken) = queue.ready.wait(jobs) else {
                                    return;
                                };
                                jobs = woken;
                            }
                        };
                        let wanted = || queue.generation.load(Ordering::Relaxed) == generation;
                        if !wanted() {
                            continue;
                        }
                        let send = |listing: Listing, done| {
                            deliver(ScanResult {
                                path: path.clone(),
                                generation,
                                listing,
                                done,
                            })
                        };
                        let listing = list_directory(Path::new(&path), &exts, |partial| {
                            wanted() && send(partial.clone(), false)
                        });
                        if wanted() && !send(listing, true) {
                            return;
                        }
                    }
                });
            if let Err(error) = spawned {
                eprintln!("could not start a folder scanner: {error}");
            }
        }
        Self { queue }
    }

    /// Queues several folders under one lock
    pub fn queue_folders(&self, paths: impl IntoIterator<Item = String>, generation: u64) {
        if let Ok(mut jobs) = self.queue.jobs.lock() {
            let before = jobs.len();
            jobs.extend(paths.into_iter().map(|p| (p, generation)));
            match jobs.len() - before {
                0 => {}
                1 => self.queue.ready.notify_one(),
                _ => self.queue.ready.notify_all(),
            }
        }
    }

    /// Drops everything queued for earlier generations.
    pub fn start_generation(&self, generation: u64) {
        self.queue.generation.store(generation, Ordering::Relaxed);
        if let Ok(mut jobs) = self.queue.jobs.lock() {
            jobs.retain(|(_, g)| *g == generation);
        }
    }
}
