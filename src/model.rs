//! Builds the overview's sections from directory listings, and keeps selection,
//! cursor and history attached to the same files while listings arrive.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::{Duration, Instant};

use crate::builder::{Builder, Built, Options};
use crate::core::{AppCore, CursorTarget, FolderSection, PhotoEntry};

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
    /// A folder header to put the cursor on
    pub folder: Option<String>,
    pub below: Option<String>,
}

pub fn join(dir: &str, name: &str) -> String {
    Path::new(dir).join(name).to_string_lossy().to_string()
}

impl AppCore {
    // ── Directory Listings ───────────────────────────────────────────────────

    /// Asks for an up-to-date listing of `dir`, at most once per load.
    pub fn want(&mut self, dir: &str) {
        // Called for every folder on every rebuild: no lock, no allocation unless
        // it is new
        if self.asked.contains(dir) {
            return;
        }
        self.want_many(vec![dir.to_string()]);
    }

    /// Asks for several folders at once
    pub fn want_many(&mut self, dirs: Vec<String>) {
        let dirs: Vec<String> = dirs
            .into_iter()
            .filter(|d| !self.asked.contains(d))
            .collect();
        if dirs.is_empty() {
            return;
        }
        self.asked.extend(dirs.iter().cloned());
        let descend =
            (self.recursive && self.aggregate.is_none()).then(|| crate::intake::Descend {
                root: self.root_path.clone(),
                show_hidden: self.show_hidden,
            });
        let seq = self.intake.next_seq();
        self.tell(crate::intake::Msg::List { dirs, descend, seq });
    }

    /// Tells the collector (see intake.rs), then takes its latest snapshot
    pub fn tell(&mut self, msg: crate::intake::Msg) {
        self.intake
            .send(msg, self.blocking, &self.supported_exts, &self.dirty);
        if self.blocking {
            self.sync_listings();
        } else {
            self.listings_in_flight = true; // until the collector's next snapshot
        }
    }

    /// Takes the collector's latest snapshot: O(1) whatever the number of listings.
    /// True if it is new.
    pub fn sync_listings(&mut self) -> bool {
        let (snap, news) = self.intake.snapshot(self.blocking);
        self.listings_in_flight = self.intake.in_flight(&snap);
        // What this thread held may be the last reference to parts of an older
        // map: freeing those is left to the collector's thread
        let old = (
            std::mem::replace(&mut self.listings, snap.listings),
            std::mem::replace(&mut self.loading_paths, snap.loading),
        );
        self.intake.discard(old, self.blocking);
        self.listing_epoch = snap.epoch;
        news
    }

    /// Forgets what has been asked for, so that the next build lists again. The
    /// old listings stay on screen until the new ones arrive.
    pub fn invalidate_listings(&mut self) {
        self.intake
            .invalidate(self.blocking, &self.supported_exts, &self.dirty);
        self.asked.clear();
        self.sync_listings();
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
        !self.loading_paths.is_empty()
            || self.listings_in_flight
            || self.refresh_pending
            || self.build_rx.is_some()
    }

    /// Takes in what the collector and the builder delivered; true if the view
    /// changed (tests)
    #[cfg(test)]
    pub fn take_results(&mut self) -> bool {
        self.take_listings();
        self.take_build()
    }

    /// Takes in what the collector thread gathered since the last pass
    pub fn take_listings(&mut self) {
        if self.sync_listings() {
            self.refresh_pending = true;
        }
    }

    /// Shows a build that finished on its worker thread, if still current, and
    /// starts the next one when due; true if the view changed
    pub fn take_build(&mut self) -> bool {
        let mut applied = false;
        if let Some(rx) = &self.build_rx {
            match rx.try_recv() {
                Ok((built, cost)) => {
                    self.build_rx = None;
                    self.refresh_cost = cost;
                    let current = self.builder().options;
                    if built.options == current && built.listing_epoch >= self.applied_epoch {
                        self.apply_built(built);
                        // If the filter dropped everything selected, start over at the top
                        if std::mem::take(&mut self.filter_reselect)
                            && self.total_selected_count() == 0
                        {
                            self.initial = Some(InitialSelection::default());
                            self.apply_initial_selection();
                        }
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
        if self.refresh_pending && self.build_rx.is_none() && self.build_due_ms() == 0 {
            self.refresh_pending = false;
            self.last_refresh = Some(Instant::now());
            let builder = self.builder();
            let (tx, rx) = std::sync::mpsc::channel();
            let spawned = std::thread::Builder::new()
                .name("pano-build".into())
                .spawn(move || {
                    crate::priority::give_way(crate::priority::BUILDING);
                    let started = Instant::now();
                    let built = builder.build();
                    if tx.send((built, started.elapsed())).is_ok() {
                        crate::scan_notifier::wake();
                    }
                });
            if spawned.is_ok() {
                self.build_rx = Some(rx);
            } else {
                self.refresh_pending = true; // tried again on the next pass
            }
        }
        applied
    }

    /// While a scan delivers, a build runs at most every other moment (it takes a
    /// core). Milliseconds until the next is due: 0 now, -1 when none is pending
    /// or one is running.
    pub fn refresh_due_ms(&self) -> i64 {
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

    /// A listing changed: the folder and those above it may hold images now.
    /// Noted for the next build, without waiting for one that is running.
    pub fn forget_barren(&mut self, dir: &str) {
        self.dirty
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .push(dir.to_string());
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
                search_mode: self.search_mode,
                flattened,
                aggregate: self.aggregate.clone(),
                revision_epoch: self.revision_epoch,
            },
            flattened: self.flattened_folders.clone(),
            revisions: self.revisions.clone(),
            listing_epoch: self.listing_epoch,
            state: Arc::clone(&self.build_state),
            dirty: Arc::clone(&self.dirty),
            columns: self.columns,
            collapsed: self.collapsed_folders.clone(),
        }
    }

    // ── Rebuilding Without Losing One's Place ────────────────────────────────

    pub fn place_of(&self, target: CursorTarget) -> Option<Place> {
        match target {
            CursorTarget::Photo(i) => self
                .photos
                .get(i)
                .map(|p| Place::Photo(p.file_path.to_string())),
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
            if self.blocking
                && built
                    .wanted
                    .iter()
                    .any(|d| !self.listings.contains_key(d.as_str()))
            {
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
    /// Puts a build on screen. Everything in proportion to the number of photos
    /// (rows, the index by path) was done by the build, and freeing the old model
    /// is left to another thread: this costs about the size of the selection.
    pub fn apply_built(&mut self, built: Built) {
        let cursor = self.place_of(self.cursor);
        let anchor = self.place_of(self.selection_anchor);
        let current = self.current_photo().map(|p| p.file_path.clone());
        let old_cursor = self.cursor;

        self.applied_epoch = built.listing_epoch;
        let old_sections = std::mem::replace(&mut self.sections, built.sections);
        let old_photos = std::mem::replace(&mut self.photos, built.photos);
        let wanted = built.wanted;
        self.want_many(wanted);
        if std::mem::take(&mut self.reverify) {
            let shown: Vec<String> = self
                .sections
                .iter()
                .map(|s| s.folder_path.clone())
                .collect();
            self.want_many(shown);
        }
        if built.columns == self.columns && built.collapsed == self.collapsed_folders {
            let old_rows = (
                std::mem::take(&mut self.rows),
                std::mem::take(&mut self.photo_positions),
                std::mem::take(&mut self.section_header_rows),
            );
            self.set_rows(built.rows);
            self.intake.discard(old_rows, self.blocking);
        } else {
            self.rebuild_rows();
        }

        let index_of = built.index_of;
        let remap = |set: &HashSet<usize>| -> HashSet<usize> {
            set.iter()
                .filter_map(|&i| old_photos.get(i))
                .filter_map(|p| index_of.get(&p.file_path).copied())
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
            .as_ref()
            .and_then(|p| index_of.get(p).copied())
            .map_or(-1, |i| i as i32);

        // The item with the focus is gone: its neighbour takes over, not the top
        let kept = cursor.and_then(|p| self.target_of(&p));
        self.cursor = kept
            .unwrap_or_else(|| self.neighbour(old_cursor, &old_sections, &old_photos, &index_of));
        if let CursorTarget::Photo(i) = self.cursor {
            if current.is_some() && self.current_index < 0 {
                self.current_index = i as i32;
            }
        }
        self.intake
            .discard((old_sections, old_photos, index_of), self.blocking);

        self.selection_anchor = anchor
            .and_then(|p| self.target_of(&p))
            .unwrap_or(self.cursor);

        self.apply_initial_selection();
        self.restore_renamed();
    }

    /// What is nearest to a cursor whose item the new model no longer has: the
    /// next one that stayed, else the one before.
    fn neighbour(
        &self,
        was: CursorTarget,
        old_sections: &[FolderSection],
        old_photos: &[PhotoEntry],
        index_of: &HashMap<Arc<str>, usize>,
    ) -> CursorTarget {
        let found = match was {
            CursorTarget::Photo(i) => {
                let stayed = |p: &PhotoEntry| {
                    let &new = index_of.get(&p.file_path)?;
                    self.photo_positions.get(new).filter(|pos| pos.visible)?;
                    Some(CursorTarget::Photo(new))
                };
                let (before, after) = old_photos.split_at(i.min(old_photos.len()));
                after
                    .iter()
                    .find_map(stayed)
                    .or_else(|| before.iter().rev().find_map(stayed))
            }
            CursorTarget::Folder(s) => {
                let stayed = |old: &FolderSection| {
                    self.sections
                        .iter()
                        .position(|new| new.folder_path == old.folder_path)
                        .map(CursorTarget::Folder)
                };
                let (before, after) = old_sections.split_at(s.min(old_sections.len()));
                after
                    .iter()
                    .find_map(stayed)
                    .or_else(|| before.iter().rev().find_map(stayed))
            }
            CursorTarget::None => None,
        };
        found.unwrap_or(CursorTarget::Folder(0))
    }

    /// Selects the first (or requested) photo of a freshly opened folder as soon
    /// as it is certain which one that is.
    fn apply_initial_selection(&mut self) {
        let Some(wanted) = self.initial.clone() else {
            return;
        };
        let done = !self.is_loading();
        // The folder that had the focus: its header, once it appears
        if let Some(folder) = &wanted.folder {
            if let Some(section) = self.sections.iter().position(|s| &s.folder_path == folder) {
                self.initial = None;
                self.cursor = CursorTarget::Folder(section);
                self.selected_photos.clear();
                self.selected_folders = HashSet::from([folder.clone()]);
                self.selection_anchor = self.cursor;
                return;
            }
            if !done {
                return;
            }
        }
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
