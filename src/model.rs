//! Builds the overview's sections from directory listings, and keeps selection,
//! cursor and history attached to the same files while listings arrive.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

use crate::core::{
    percent_encode_path, AppCore, ChildDirItem, CursorTarget, FolderSection, PhotoEntry,
};
use crate::scan::{list_directory, Listing};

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
        if self.fresh.contains(dir) || !self.requested.insert(dir.to_string()) {
            return;
        }
        if self.blocking {
            let listing = list_directory(Path::new(dir), &self.supported_exts, |_| true);
            if self.listings.get(dir) != Some(&listing) {
                self.listings.insert(dir.to_string(), listing);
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

    /// Forgets what has been asked for, so that the next build lists again. The
    /// old listings stay on screen until the new ones arrive.
    pub fn invalidate_listings(&mut self) {
        self.generation += 1;
        if let Some(scanner) = &self.scanner {
            scanner.start_generation(self.generation);
        }
        self.requested.clear();
        self.loading_paths.clear();
    }

    pub fn is_unlisted(&self, dir: &str) -> bool {
        self.loading_paths.contains(dir) && !self.listings.contains_key(dir)
    }

    pub fn is_loading(&self) -> bool {
        !self.loading_paths.is_empty()
    }

    /// Takes in what the workers have found. Returns true if anything changed.
    pub fn poll(&mut self) -> bool {
        let mut changed = false;
        while let Some(result) = self.scanner.as_ref().and_then(|s| s.try_result()) {
            if result.generation != self.generation {
                continue;
            }
            let known = self.listings.get(&result.path);
            // A partial listing never replaces a fuller one from an earlier load.
            let shrinks = !result.done
                && known.is_some_and(|k| k.photos.len() > result.listing.photos.len());
            if !shrinks && known != Some(&result.listing) {
                self.listings.insert(result.path.clone(), result.listing);
                self.listing_epoch += 1;
                changed = true;
            }
            if result.done && self.loading_paths.remove(&result.path) {
                changed = true;
            }
        }
        if changed {
            self.refresh_model();
            self.rebuild_file_tree();
        }
        changed
    }

    // ── Sections ─────────────────────────────────────────────────────────────

    fn visible_name(&self, name: &str) -> bool {
        self.show_hidden || !name.starts_with('.')
    }

    fn rel_path(&self, dir: &str) -> String {
        match Path::new(dir).strip_prefix(&self.root_path) {
            Ok(rest) if rest.as_os_str().is_empty() => ".".to_string(),
            Ok(rest) => format!("./{}", rest.to_string_lossy()),
            Err(_) => dir.to_string(),
        }
    }

    /// Appends the photo to the model unless the filter hides it.
    fn add_photo(&mut self, dir: &str, name: &str, shown_as: String, into: &mut Vec<usize>) {
        let rel_folder = self.rel_path(dir);
        let query = self.search_query.trim().to_lowercase();
        if !query.is_empty()
            && !name.to_lowercase().contains(&query)
            && !rel_folder.to_lowercase().contains(&query)
        {
            return;
        }
        let file_path = join(dir, name);
        let mut encoded = percent_encode_path(&file_path);
        if let Some(revision) = self.revisions.get(&file_path) {
            encoded = format!("{encoded}?v={revision}");
        }
        let global_index = self.photos.len();
        self.photos.push(PhotoEntry {
            global_index,
            file_name: shown_as,
            file_path,
            folder_path: dir.to_string(),
            rel_folder,
            thumb_url: format!("image://thumb/{encoded}"),
            full_url: format!("image://full/{encoded}"),
        });
        into.push(global_index);
    }

    /// The images of `dir`, and of everything below it when `deep`. Names are
    /// shown relative to `base`. Returns true while parts are still loading.
    fn gather(
        &mut self,
        dir: &str,
        base: &str,
        deep: bool,
        seen: &mut HashSet<String>,
        into: &mut Vec<usize>,
    ) -> bool {
        self.want(dir);
        // Reading a folder again is done quietly: what is known stays on screen.
        let mut loading = self.is_unlisted(dir);
        let listing = self.listings.get(dir).cloned().unwrap_or_default();
        for name in listing.photos.iter().filter(|n| self.visible_name(n)).cloned().collect::<Vec<_>>() {
            let path = join(dir, &name);
            if !seen.insert(path.clone()) {
                continue;
            }
            let shown_as = Path::new(&path)
                .strip_prefix(base)
                .map(|r| r.to_string_lossy().to_string())
                .unwrap_or_else(|_| name.clone());
            self.add_photo(dir, &name, shown_as, into);
        }
        if deep {
            for sub in listing.subdirs {
                if self.visible_name(&sub) {
                    loading |= self.gather(&join(dir, &sub), base, deep, seen, into);
                }
            }
        }
        loading
    }

    fn child_dirs(&self, dir: &str, listing: &Listing) -> Vec<ChildDirItem> {
        listing
            .subdirs
            .iter()
            .filter(|n| self.visible_name(n))
            .map(|name| ChildDirItem {
                name: name.clone(),
                path: join(dir, name),
            })
            .collect()
    }

    fn build_sections(&mut self, dir: &str) {
        let is_root = dir == self.root_path;
        let flattened = self.flattened_folders.contains(dir);
        self.want(dir);
        let listing = self.listings.get(dir).cloned().unwrap_or_default();
        let child_dirs = self.child_dirs(dir, &listing);

        let mut photos = Vec::new();
        let loading = self.gather(dir, dir, flattened, &mut HashSet::new(), &mut photos);

        // Folders without images (once known) stay out of the way.
        let include = !photos.is_empty()
            || loading
            || flattened
            || (self.show_empty_folders && self.search_query.trim().is_empty())
            || (!self.recursive && is_root);
        if include {
            let rel = self.rel_path(dir);
            self.sections.push(FolderSection {
                heading: format!("{rel}:"),
                folder_path: dir.to_string(),
                folder_name: folder_name(dir),
                is_root,
                is_flattened: flattened,
                is_loading: loading,
                photo_indices: photos,
                child_dirs: if flattened { Vec::new() } else { child_dirs.clone() },
            });
        }
        if self.recursive && !flattened {
            for child in child_dirs {
                self.build_sections(&child.path);
            }
        }
    }

    fn build_aggregate(&mut self, spec: &Aggregate) {
        let mut seen = HashSet::new();
        let mut photos = Vec::new();
        let mut loading = false;
        let root = self.root_path.clone();
        for folder in &spec.folders {
            loading |= self.gather(folder, &root, spec.recursive, &mut seen, &mut photos);
        }
        for path in &spec.photos {
            let (Some(dir), Some(name)) = (Path::new(path).parent(), Path::new(path).file_name())
            else {
                continue;
            };
            if seen.insert(path.clone()) && Path::new(path).exists() {
                let name = name.to_string_lossy().to_string();
                self.add_photo(&dir.to_string_lossy(), &name, name.clone(), &mut photos);
            }
        }
        let depth = if spec.recursive { "with subfolders" } else { "direct images" };
        let mut parts = Vec::new();
        if !spec.folders.is_empty() {
            parts.push(format!("{} folder(s), {depth}", spec.folders.len()));
        }
        if !spec.photos.is_empty() {
            parts.push(format!("{} picked image(s)", spec.photos.len()));
        }
        self.sections.push(FolderSection {
            heading: format!("Aggregate: {}", parts.join(" + ")),
            folder_path: AGGREGATE_PATH.to_string(),
            folder_name: "Aggregate".to_string(),
            is_root: true,
            is_flattened: true,
            is_loading: loading,
            photo_indices: photos,
            child_dirs: Vec::new(),
        });
    }

    // ── Rebuilding Without Losing One's Place ────────────────────────────────

    pub fn place_of(&self, target: CursorTarget) -> Option<Place> {
        match target {
            CursorTarget::Photo(i) => self.photos.get(i).map(|p| Place::Photo(p.file_path.clone())),
            CursorTarget::Folder(s) => self
                .sections
                .get(s)
                .map(|s| Place::Folder(s.folder_path.clone())),
            CursorTarget::None => None,
        }
    }

    pub fn photo_index(&self, path: &str) -> Option<usize> {
        self.photos.iter().position(|p| p.file_path == path)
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

    /// Rebuilds sections from the listings known right now.
    pub fn refresh_model(&mut self) {
        if self.root_path.is_empty() {
            return;
        }
        let old_paths: Vec<String> = self.photos.iter().map(|p| p.file_path.clone()).collect();
        let cursor = self.place_of(self.cursor);
        let anchor = self.place_of(self.selection_anchor);
        let current = self.current_photo().map(|p| p.file_path.clone());

        self.sections.clear();
        self.photos.clear();
        match self.aggregate.clone() {
            Some(spec) => self.build_aggregate(&spec),
            None => {
                let root = self.root_path.clone();
                self.build_sections(&root);
            }
        }
        if self.sections.is_empty() {
            let root = self.root_path.clone();
            let listing = self.listings.get(&root).cloned().unwrap_or_default();
            self.sections.push(FolderSection {
                heading: ".:".to_string(),
                folder_name: folder_name(&root),
                is_root: true,
                is_flattened: false,
                is_loading: self.is_loading(),
                photo_indices: Vec::new(),
                child_dirs: self.child_dirs(&root, &listing),
                folder_path: root,
            });
        }
        self.rebuild_rows();

        let index_of: HashMap<&str, usize> = self
            .photos
            .iter()
            .map(|p| (p.file_path.as_str(), p.global_index))
            .collect();
        let remap = |set: &HashSet<usize>| -> HashSet<usize> {
            set.iter()
                .filter_map(|&i| old_paths.get(i))
                .filter_map(|p| index_of.get(p.as_str()).copied())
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
            .and_then(|p| index_of.get(p.as_str()).copied())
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
                .position(|p| Path::new(&p.folder_path).starts_with(below))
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
