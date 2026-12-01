//! Builds the overview's sections from directory listings, and keeps selection,
//! cursor and history attached to the same files while listings arrive.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::{Duration, Instant};

use crate::builder::{Builder, Built, Options};
use crate::core::{AppCore, CursorTarget};
use crate::scan::list_directory;

pub const AGGREGATE_PATH: &str = "aggregate:";

/// A flat view over hand-picked images and folders.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Aggregate {
    pub photos: Vec<String>,
    pub folders: Vec<String>,
    pub recursive: bool,
}

/// A cursor position that survives the model being rebuilt.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Place {
    Photo(String),
    Folder(String),
}

/// What to put the cursor on once it has been listed.
#[derive(Clone, Debug, Default)]
pub struct InitialSelection {
    pub file: Option<String>,
    pub below: Option<String>,
}

pub fn join(dir: &str, name: &str) -> String {
    Path::new(dir).join(name).to_string_lossy().to_string()
}

impl AppCore {
    // ── Directory Listings ───────────────────────────────────────────────────

    /// Asks for an up-to-date listing of `dir`, at most once per load.
    pub fn want(&mut self, dir: &str) {
        // Called for every folder on every rebuild: no allocation unless it is new
        if self.fresh.contains(dir) || self.requested.contains(dir) {
            return;
        }
        self.requested.insert(dir.to_string());
        if self.blocking {
            let listing = list_directory(Path::new(dir), &self.supported_exts, |_| true);
            if self.listings.get(dir).map(|l| l.as_ref()) != Some(&listing) {
                self.forget_barren(dir);
                self.listings.insert(dir.to_string(), Arc::new(listing));
                self.listing_epoch += 1;
            }
        } else {
            self.loading_paths.insert(dir.to_string());
            let (exts, generation) = (&self.supported_exts, self.generation);
            self.scanner
                .get_or_insert_with(|| {
                    let scanner = crate::scan::Scanner::new(exts.clone());
                    scanner.start_generation(generation);
                    scanner
                })
                .request(dir, generation);
        }
    }

    /// Asks for several folders at once (one lock on the scanner's queue)
    pub fn want_many(&mut self, dirs: Vec<String>) {
        if self.blocking {
            for dir in &dirs {
                self.want(dir);
            }
            return;
        }
        let mut fresh = Vec::new();
        for dir in dirs {
            if self.fresh.contains(&dir) || self.requested.contains(&dir) {
                continue;
            }
            self.requested.insert(dir.clone());
            self.loading_paths.insert(dir.clone());
            fresh.push(dir);
        }
        if fresh.is_empty() {
            return;
        }
        let (exts, generation) = (&self.supported_exts, self.generation);
        self.scanner
            .get_or_insert_with(|| {
                let scanner = crate::scan::Scanner::new(exts.clone());
                scanner.start_generation(generation);
                scanner
            })
            .request_many(fresh, generation);
    }

    /// Forgets what has been asked for, so that the next build lists again. The
    /// old listings stay on screen until the new ones arrive.
    pub fn invalidate_listings(&mut self) {
        self.generation += 1;
        if let Some(scanner) = &self.scanner {
            scanner.start_generation(self.generation);
        }
        self.requested.clear();
        self.loading_paths.clear();
        // The first listings of a load are shown at once
        self.last_refresh = None;
        self.refresh_cost = Duration::ZERO;
    }

    pub fn is_unlisted(&self, dir: &str) -> bool {
        self.loading_paths.contains(dir) && !self.listings.contains_key(dir)
    }

    /// Folders are still being listed, or the view does not show all that has
    /// been listed yet
    pub fn is_loading(&self) -> bool {
        !self.loading_paths.is_empty() || self.refresh_pending || self.build_rx.is_some()
    }

    /// Takes in what the workers have found, and asks at once for the subfolders
    /// it reveals, so that scanning runs at the disk's pace whatever the view does.
    /// The model is rebuilt when due (see `refresh_due_ms`). Returns true if it was.
    pub fn poll(&mut self) -> bool {
        // Taking in is bounded: what does not fit in a few milliseconds waits for
        // the next pass, after the event loop has handled input and drawing
        let budget = Instant::now();
        self.results_waiting = false;
        let mut discovered: Vec<String> = Vec::new();
        let mut changed_dirs: Vec<String> = Vec::new();
        loop {
            if budget.elapsed() >= Duration::from_millis(8) {
                self.results_waiting = true;
                break;
            }
            let Some(result) = self.scanner.as_ref().and_then(|s| s.try_result()) else {
                break;
            };
            if result.generation != self.generation {
                continue;
            }
            let known = self.listings.get(&result.path).map(|l| l.as_ref());
            // A partial listing never replaces a fuller one from an earlier load.
            let shrinks = !result.done
                && known.is_some_and(|k| k.photos.len() > result.listing.photos.len());
            if !shrinks && known != Some(&result.listing) {
                if result.done && self.descends_into(&result.path) {
                    for sub in &result.listing.subdirs {
                        if self.visible_name(sub) {
                            discovered.push(join(&result.path, sub));
                        }
                    }
                }
                changed_dirs.push(result.path.clone());
                self.listings.insert(result.path.clone(), Arc::new(result.listing));
                self.listing_epoch += 1;
                self.refresh_pending = true;
            }
            if result.done && self.loading_paths.remove(&result.path) {
                self.refresh_pending = true;
            }
        }
        self.dirty.lock().unwrap_or_else(|e| e.into_inner()).extend(changed_dirs);
        self.want_many(discovered);
        // A build finished on its worker thread: shown if still current
        let mut applied = false;
        if let Some(rx) = &self.build_rx {
            match rx.try_recv() {
                Ok((built, cost)) => {
                    self.build_rx = None;
                    self.refresh_cost = cost;
                    let current = self.builder().options;
                    if built.options == current && built.listing_epoch >= self.applied_epoch {
                        self.apply_built(built);
                        self.rebuild_file_tree();
                        applied = true;
                    } else {
                        self.refresh_pending = true;
                    }
                }
                Err(std::sync::mpsc::TryRecvError::Empty) => {}
                Err(std::sync::mpsc::TryRecvError::Disconnected) => self.build_rx = None,
            }
        }
        // While a scan runs, builds happen on a worker thread: in a large tree they
        // take hundreds of milliseconds, which the interface never waits for
        // A build waits until the queue is drained: one over half the new listings
        // would be shown and then replaced straight away
        if self.refresh_pending && !self.results_waiting && self.build_rx.is_none() && self.build_due_ms() == 0 {
            self.refresh_pending = false;
            self.last_refresh = Some(Instant::now());
            let builder = self.builder();
            let (tx, rx) = std::sync::mpsc::channel();
            std::thread::spawn(move || {
                let started = Instant::now();
                let built = builder.build();
                if tx.send((built, started.elapsed())).is_ok() {
                    crate::scan_notifier::wake();
                }
            });
            self.build_rx = Some(rx);
        }
        applied
    }

    /// Whether the overview lists the subfolders of `dir` (recursively below the
    /// prime folder)
    fn descends_into(&self, dir: &str) -> bool {
        self.recursive && self.aggregate.is_none() && Path::new(dir).starts_with(&self.root_path)
    }

    /// While a scan delivers, a build runs at most every other moment (it takes a
    /// core). Milliseconds until the next is due: 0 now, -1 when none is pending
    /// or one is running.
    pub fn refresh_due_ms(&self) -> i64 {
        // Listings left over from a bounded pass are taken in on the next turn of
        // the event loop, after pending input and drawing
        if self.results_waiting {
            return 0;
        }
        self.build_due_ms()
    }

    /// Milliseconds until the next build may start: 0 now, -1 when none is
    /// pending or one is running
    fn build_due_ms(&self) -> i64 {
        // A running build wakes the GUI thread when it is done
        if !self.refresh_pending || self.build_rx.is_some() {
            return -1;
        }
        let Some(last) = self.last_refresh else {
            return 0;
        };
        if self.loading_paths.is_empty() {
            return 0; // the scan is over: show the result at once
        }
        // Builds no longer block anything, but each takes a core while it runs
        let interval = (self.refresh_cost * 2).max(Duration::from_millis(100));
        interval.saturating_sub(last.elapsed()).as_millis() as i64
    }

    // ── Sections ─────────────────────────────────────────────────────────────

    fn visible_name(&self, name: &str) -> bool {
        self.show_hidden || !name.starts_with('.')
    }

    /// A listing changed: the folder and those above it may hold images now.
    /// Noted for the next build, without waiting for one that is running.
    pub fn forget_barren(&mut self, dir: &str) {
        self.dirty.lock().unwrap_or_else(|e| e.into_inner()).push(dir.to_string());
    }

    /// The snapshot a build works from: copying the listings is O(1)
    pub fn builder(&self) -> Builder {
        let mut flattened: Vec<String> = self.flattened_folders.iter().cloned().collect();
        flattened.sort();
        Builder {
            listings: self.listings.clone(),
            options: Options {
                root_path: self.root_path.clone(),
                recursive: self.recursive,
                show_empty_folders: self.show_empty_folders,
                show_hidden: self.show_hidden,
                search_query: self.search_query.clone(),
                flattened,
                aggregate: self.aggregate.clone(),
                revision_epoch: self.revision_epoch,
            },
            flattened: self.flattened_folders.clone(),
            revisions: self.revisions.clone(),
            listing_epoch: self.listing_epoch,
            state: Arc::clone(&self.build_state),
            dirty: Arc::clone(&self.dirty),
        }
    }

    // ── Rebuilding Without Losing One's Place ────────────────────────────────

    pub fn place_of(&self, target: CursorTarget) -> Option<Place> {
        match target {
            CursorTarget::Photo(i) => self.photos.get(i).map(|p| Place::Photo(p.file_path.to_string())),
            CursorTarget::Folder(s) => self
                .sections
                .get(s)
                .map(|s| Place::Folder(s.folder_path.clone())),
            CursorTarget::None => None,
        }
    }

    pub fn photo_index(&self, path: &str) -> Option<usize> {
        self.photos.iter().position(|p| &*p.file_path == path)
    }

    pub fn target_of(&self, place: &Place) -> Option<CursorTarget> {
        match place {
            Place::Photo(path) => self.photo_index(path).map(CursorTarget::Photo),
            Place::Folder(path) => self
                .sections
                .iter()
                .position(|s| &s.folder_path == path)
                .map(CursorTarget::Folder),
        }
    }

    /// Rebuilds sections from the listings known right now, on the spot.
    pub fn refresh_model(&mut self) {
        if self.root_path.is_empty() {
            return;
        }
        self.refresh_pending = false;
        loop {
            let built = self.builder().build();
            // Listed on the spot when blocking (tests): build again with them, and
            // show only the complete result
            if self.blocking && built.wanted.iter().any(|d| !self.listings.contains_key(d)) {
                let known = self.listings.len();
                for dir in &built.wanted {
                    self.want(dir);
                }
                if self.listings.len() > known {
                    continue;
                }
            }
            self.apply_built(built);
            break;
        }
    }

    /// Puts a build's sections and photos in place, keeping cursor, selection and
    /// history on the same files, and asks for the folders it found unlisted.
    pub fn apply_built(&mut self, built: Built) {
        let old_paths: Vec<Arc<str>> = self.photos.iter().map(|p| Arc::clone(&p.file_path)).collect();
        let cursor = self.place_of(self.cursor);
        let anchor = self.place_of(self.selection_anchor);
        let current = self.current_photo().map(|p| p.file_path.clone());

        self.applied_epoch = built.listing_epoch;
        self.sections = built.sections;
        self.photos = built.photos;
        for dir in &built.wanted {
            self.want(dir);
        }
        self.rebuild_rows();

        let index_of: HashMap<&str, usize> = self
            .photos
            .iter()
            .map(|p| (&*p.file_path, p.global_index))
            .collect();
        let remap = |set: &HashSet<usize>| -> HashSet<usize> {
            set.iter()
                .filter_map(|&i| old_paths.get(i))
                .filter_map(|p| index_of.get(&**p).copied())
                .collect()
        };
        self.selected_photos = remap(&self.selected_photos);
        for (photos, _) in &mut self.selection_history {
            *photos = remap(photos);
        }
        if let Some((photos, _)) = &mut self.band_base {
            *photos = remap(photos);
        }
        self.shift_base = None;
        self.current_index = current
            .and_then(|p| index_of.get(&*p).copied())
            .map_or(-1, |i| i as i32);
        drop(index_of);

        self.cursor = cursor
            .and_then(|p| self.target_of(&p))
            .unwrap_or(CursorTarget::Folder(0));
        self.selection_anchor = anchor
            .and_then(|p| self.target_of(&p))
            .unwrap_or(self.cursor);

        self.apply_initial_selection();
    }

    /// Selects the first (or requested) photo of a freshly opened folder as soon
    /// as it is certain which one that is.
    fn apply_initial_selection(&mut self) {
        let Some(wanted) = self.initial.clone() else {
            return;
        };
        let done = !self.is_loading();
        let found = if let Some(file) = &wanted.file {
            self.photo_index(file)
                .or_else(|| (done && !self.photos.is_empty()).then_some(0))
        } else if let Some(below) = &wanted.below {
            self.photos
                .iter()
                .position(|p| Path::new(&*p.folder_path).starts_with(below))
                .or_else(|| (done && !self.photos.is_empty()).then_some(0))
        } else {
            // The first photo is settled once nothing before it is still loading.
            self.sections
                .iter()
                .take_while(|s| !(s.is_loading && s.photo_indices.is_empty()))
                .find_map(|s| s.photo_indices.first().copied())
        };
        if let Some(index) = found {
            self.initial = None;
            self.cursor = CursorTarget::Photo(index);
            self.current_index = index as i32;
            self.selected_photos = HashSet::from([index]);
            self.selected_folders.clear();
            self.selection_anchor = self.cursor;
            if let Some(pos) = self.photo_positions.get(index) {
                self.preferred_col = pos.col;
            }
        } else if done {
            self.initial = None;
            self.cursor = CursorTarget::Folder(0);
            self.selected_folders = HashSet::from([self.sections[0].folder_path.clone()]);
            self.selection_anchor = self.cursor;
        }
    }
}

pub fn folder_name(dir: &str) -> String {
    Path::new(dir)
        .file_name()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| "/".to_string())
}

/// Whether `path` lies strictly inside `folder`.
pub fn is_inside(path: &str, folder: &str) -> bool {
    path != folder && PathBuf::from(path).starts_with(folder)
}
