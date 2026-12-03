//! Builds the overview's sections and photos from directory listings.
//!
//! A `Builder` holds a snapshot of everything a build reads, so it can run on a
//! worker thread while the GUI thread keeps taking in listings: in a tree like
//! the home folder, with tens of thousands of folders, a build takes hundreds of
//! milliseconds and must not hold up the interface. User actions run the same
//! code on the spot.

use std::collections::hash_map::DefaultHasher;
use std::collections::{HashMap, HashSet};
use std::hash::{Hash, Hasher};
use std::path::Path;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex};

use crate::core::{
    group_rows, percent_encode_path, CachedPhotos, ChildDirItem, FolderSection, PhotoEntry,
    RowGrouping,
};
use crate::model::{join, Aggregate, AGGREGATE_PATH};
use crate::scan::Listing;

/// What one build carries over to the next: which subtrees hold no images, and
/// the photo entries of each folder. Shared with worker threads.
#[derive(Default)]
pub struct BuildState {
    /// Folders whose whole subtree is listed and holds no images (most folders
    /// of a home folder); valid for the options in `barren_key`
    pub barren: HashSet<String>,
    pub barren_key: String,
    /// Built photo entries per folder, valid for `photo_cache_key`
    pub photo_cache: HashMap<String, CachedPhotos>,
    pub photo_cache_key: String,
}

/// Folders whose listing changed since the last build. Kept apart from the
/// state, so that the GUI thread never waits for a build to note one.
pub type Dirty = Arc<Mutex<Vec<String>>>;

/// The options a build depends on; a result built for others is thrown away
#[derive(Clone, PartialEq, Eq, Debug)]
pub struct Options {
    pub root_path: String,
    pub recursive: bool,
    pub show_empty_folders: bool,
    pub show_hidden: bool,
    pub search_query: String,
    pub flattened: Vec<String>,
    pub aggregate: Option<Aggregate>,
    pub revision_epoch: u64,
}

pub struct Builder {
    pub listings: im::HashMap<Arc<str>, Arc<Listing>>,
    pub options: Options,
    pub flattened: HashSet<String>,
    pub revisions: HashMap<String, u32>,
    pub listing_epoch: u64,
    pub state: Arc<Mutex<BuildState>>,
    pub dirty: Dirty,
    /// What the rows are grouped for: they are ready when these still hold
    pub columns: usize,
    pub collapsed: HashSet<String>,
}

/// What a build produced
pub struct Built {
    pub options: Options,
    pub listing_epoch: u64,
    pub sections: Vec<FolderSection>,
    pub photos: Vec<PhotoEntry>,
    /// Folders met that are not listed yet
    pub wanted: Vec<String>,
    /// The rows, for `columns` and `collapsed`
    pub rows: RowGrouping,
    pub columns: usize,
    pub collapsed: HashSet<String>,
    /// Each photo's index by path, to carry selection over
    pub index_of: HashMap<Arc<str>, usize>,
}

/// Ids of built photo entries, unique for the life of the process
static NEXT_ID: AtomicU64 = AtomicU64::new(1);

/// A section's stamp: everything the grid shows of it but its position
fn stamp(section: &FolderSection, entry_ids: &[u64]) -> u64 {
    let mut h = DefaultHasher::new();
    section.heading.hash(&mut h);
    section.folder_path.hash(&mut h);
    section.is_root.hash(&mut h);
    section.is_flattened.hash(&mut h);
    section.is_loading.hash(&mut h);
    section.photo_indices.len().hash(&mut h);
    entry_ids.hash(&mut h);
    for child in &section.child_dirs {
        child.path.hash(&mut h);
        child.loading.hash(&mut h);
    }
    h.finish()
}

/// The working part of a build: the snapshot, the state and the output
struct Run<'a> {
    b: &'a Builder,
    state: &'a mut BuildState,
    sections: Vec<FolderSection>,
    photos: Vec<PhotoEntry>,
    wanted: Vec<String>,
    query: String,
    /// The ids of the photo entries gathered for the section being built
    gathered: Vec<u64>,
}

impl Builder {
    pub fn build(&self) -> Built {
        let mut state = self.state.lock().unwrap_or_else(|e| e.into_inner());
        // Listings that changed: those folders, and those above, may hold images now
        let dirty = std::mem::take(&mut *self.dirty.lock().unwrap_or_else(|e| e.into_inner()));
        if !state.barren.is_empty() {
            for dir in dirty {
                let mut at = Some(Path::new(&dir));
                while let Some(path) = at {
                    state.barren.remove(path.to_string_lossy().as_ref());
                    at = path.parent();
                }
            }
        }
        let o = &self.options;
        let barren_key = format!(
            "{}|{}|{}|{}|{}|{:?}",
            o.root_path,
            o.recursive,
            o.show_empty_folders,
            o.show_hidden,
            o.search_query,
            o.flattened
        );
        if barren_key != state.barren_key {
            state.barren.clear();
            state.barren_key = barren_key;
        }
        let cache_key = format!(
            "{}|{}|{}|{}",
            o.root_path, o.search_query, o.show_hidden, o.revision_epoch
        );
        if cache_key != state.photo_cache_key {
            state.photo_cache.clear();
            state.photo_cache_key = cache_key;
        }

        let mut run = Run {
            b: self,
            state: &mut state,
            sections: Vec::new(),
            photos: Vec::new(),
            wanted: Vec::new(),
            query: o.search_query.trim().to_lowercase(),
            gathered: Vec::new(),
        };
        match &o.aggregate {
            Some(spec) => run.build_aggregate(spec),
            None => {
                run.build_sections(&o.root_path);
            }
        }
        if run.sections.is_empty() {
            let root = o.root_path.clone();
            let listing = self
                .listings
                .get(root.as_str())
                .cloned()
                .unwrap_or_default();
            let child_dirs = run.child_dirs(&root, &listing);
            let mut section = FolderSection {
                heading: ".:".to_string(),
                is_root: true,
                is_flattened: false,
                is_loading: !self.listings.contains_key(root.as_str()),
                photo_indices: Vec::new(),
                child_dirs,
                folder_path: root,
                stamp: 0,
            };
            section.stamp = stamp(&section, &[]);
            run.sections.push(section);
        }
        let rows = group_rows(
            &run.sections,
            run.photos.len(),
            self.columns,
            &self.collapsed,
        );
        let index_of = run
            .photos
            .iter()
            .map(|p| (Arc::clone(&p.file_path), p.global_index))
            .collect();
        Built {
            options: self.options.clone(),
            listing_epoch: self.listing_epoch,
            sections: run.sections,
            photos: run.photos,
            wanted: run.wanted,
            rows,
            columns: self.columns,
            collapsed: self.collapsed.clone(),
            index_of,
        }
    }
}

impl Run<'_> {
    fn visible_name(&self, name: &str) -> bool {
        self.b.options.show_hidden || !name.starts_with('.')
    }

    fn rel_path(&self, dir: &str) -> String {
        match Path::new(dir).strip_prefix(&self.b.options.root_path) {
            Ok(rest) if rest.as_os_str().is_empty() => ".".to_string(),
            Ok(rest) => format!("./{}", rest.to_string_lossy()),
            Err(_) => dir.to_string(),
        }
    }

    /// The listing of `dir`, noting it as wanted when there is none yet
    fn listing(&mut self, dir: &str) -> Option<Arc<Listing>> {
        let listing = self.b.listings.get(dir).cloned();
        if listing.is_none() {
            self.wanted.push(dir.to_string());
        }
        listing
    }

    /// The entry of one image of `dir`, or None if the search filter hides it
    fn photo_entry(&self, dir: &str, name: &str, shown_as: String) -> Option<PhotoEntry> {
        let rel_folder = self.rel_path(dir);
        // Every word of the filter must be somewhere in the folder's path or the file's name
        if !self.query.is_empty() {
            let name_lc = name.to_lowercase();
            let folder_lc = rel_folder.to_lowercase();
            if !self
                .query
                .split_whitespace()
                .all(|word| name_lc.contains(word) || folder_lc.contains(word))
            {
                return None;
            }
        }
        let file_path = join(dir, name);
        let mut encoded = percent_encode_path(&file_path);
        if let Some(revision) = self.b.revisions.get(&file_path) {
            encoded = format!("{encoded}?v={revision}");
        }
        Some(PhotoEntry {
            global_index: 0,
            file_name: shown_as.into(),
            folder_path: dir.into(),
            rel_folder: rel_folder.into(),
            thumb_url: format!("image://thumb/{encoded}").into(),
            full_url: format!("image://full/{encoded}").into(),
            file_path: file_path.into(),
        })
    }

    /// The shown images of `dir` with names relative to `base`, from the cache
    /// while its listing is unchanged: reusing them is a matter of reference counts
    fn dir_photos(
        &mut self,
        dir: &str,
        base: &str,
        listing: &Arc<Listing>,
    ) -> Arc<Vec<PhotoEntry>> {
        if let Some(cached) = self.state.photo_cache.get(dir) {
            if Arc::ptr_eq(&cached.listing, listing) && cached.base == base {
                self.gathered.push(cached.id);
                return Arc::clone(&cached.entries);
            }
        }
        let entries: Vec<PhotoEntry> = listing
            .photos
            .iter()
            .filter(|name| self.visible_name(name))
            .filter_map(|name| {
                let path = join(dir, name);
                let shown_as = Path::new(&path)
                    .strip_prefix(base)
                    .map(|r| r.to_string_lossy().to_string())
                    .unwrap_or_else(|_| name.clone());
                self.photo_entry(dir, name, shown_as)
            })
            .collect();
        let entries = Arc::new(entries);
        let id = NEXT_ID.fetch_add(1, Ordering::Relaxed);
        self.state.photo_cache.insert(
            dir.to_string(),
            CachedPhotos {
                listing: Arc::clone(listing),
                base: base.to_string(),
                entries: Arc::clone(&entries),
                id,
            },
        );
        self.gathered.push(id);
        entries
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
        let Some(listing) = self.listing(dir) else {
            return true;
        };
        let entries = self.dir_photos(dir, base, &listing);
        self.photos.reserve(entries.len());
        for entry in entries.iter() {
            // Only views over several folders can meet an image twice
            if (deep || !seen.is_empty()) && !seen.insert(entry.file_path.to_string()) {
                continue;
            }
            let mut entry = entry.clone();
            entry.global_index = self.photos.len();
            into.push(entry.global_index);
            self.photos.push(entry);
        }
        let mut loading = false;
        if deep {
            for sub in &listing.subdirs {
                if self.visible_name(sub) {
                    loading |= self.gather(&join(dir, sub), base, deep, seen, into);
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
                loading: false,
            })
            .collect()
    }

    /// Adds the sections of `dir` and below. Returns whether any were added and
    /// whether anything below is still being listed.
    fn build_sections(&mut self, dir: &str) -> (bool, bool) {
        if self.state.barren.contains(dir) {
            return (false, false);
        }
        let o = &self.b.options;
        let before = self.sections.len();
        let is_root = dir == o.root_path;
        let flattened = self.b.flattened.contains(dir);
        let recursive = o.recursive;
        let show_empty = o.show_empty_folders && o.search_query.trim().is_empty();
        let listing = self.listing(dir);
        let listed = listing.is_some();
        let child_dirs = listing
            .as_ref()
            .map(|l| self.child_dirs(dir, l))
            .unwrap_or_default();

        let mut photos = Vec::new();
        self.gathered.clear();
        let loading = !listed || self.gather(dir, dir, flattened, &mut HashSet::new(), &mut photos);
        let gathered = std::mem::take(&mut self.gathered);

        // Folders without images stay out of the way, and so do folders still being
        // listed until they turn out to hold images: in a tree like the home folder
        // most of tens of thousands of folders hold none. The prime folder's header
        // and the status bar show that a scan is still going.
        let include = !photos.is_empty()
            || (loading && is_root)
            || flattened
            || show_empty
            || (!recursive && is_root);
        if include {
            let rel = self.rel_path(dir);
            let section = FolderSection {
                heading: format!("{rel}:"),
                folder_path: dir.to_string(),
                is_root,
                is_flattened: flattened,
                is_loading: loading,
                photo_indices: photos,
                child_dirs: if flattened {
                    Vec::new()
                } else {
                    child_dirs.clone()
                },
                stamp: 0,
            };
            self.sections.push(section);
        }
        let shown = include.then(|| self.sections.len() - 1);
        let mut subtree_loading = loading;
        let mut children_loading = Vec::with_capacity(child_dirs.len());
        let mut children_shown = Vec::with_capacity(child_dirs.len());
        if recursive && !flattened {
            for child in &child_dirs {
                let (produced, below_loading) = self.build_sections(&child.path);
                subtree_loading |= below_loading;
                // A chip waits on a subfolder that is undetermined: still being read,
                // and no images found in it so far
                children_loading.push(below_loading && !produced);
                children_shown.push(produced);
            }
        } else {
            children_loading = child_dirs
                .iter()
                .map(|c| !self.b.listings.contains_key(c.path.as_str()))
                .collect();
            children_shown = vec![false; child_dirs.len()];
        }
        if let Some(i) = shown {
            let section = &mut self.sections[i];
            for (child, loading) in section.child_dirs.iter_mut().zip(&children_loading) {
                child.loading = *loading;
            }
            let shown_below: HashSet<String> = section
                .child_dirs
                .iter()
                .zip(&children_shown)
                .filter(|(_, shown)| **shown)
                .map(|(c, _)| c.path.clone())
                .collect();
            // The filter applies to the chips as well: a subfolder is offered while every
            // word of the filter is in its path, or while it has matching images itself.
            // (Looked into above regardless: what is inside a subfolder may match when
            // its own name does not.)
            if !self.query.is_empty() {
                let words: Vec<&str> = self.query.split_whitespace().collect();
                let root = &self.b.options.root_path;
                section.child_dirs.retain(|child| {
                    let rel = match Path::new(&child.path).strip_prefix(root) {
                        Ok(rest) => rest.to_string_lossy().to_lowercase(),
                        Err(_) => child.path.to_lowercase(),
                    };
                    shown_below.contains(&child.path) || words.iter().all(|w| rel.contains(w))
                });
            }
            section.stamp = stamp(section, &gathered);
        }
        let produced = self.sections.len() > before;
        if !produced && !subtree_loading {
            self.state.barren.insert(dir.to_string());
        }
        (produced, subtree_loading)
    }

    fn build_aggregate(&mut self, spec: &Aggregate) {
        let mut seen = HashSet::new();
        let mut photos = Vec::new();
        let mut loading = false;
        let root = self.b.options.root_path.clone();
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
                if let Some(mut entry) =
                    self.photo_entry(&dir.to_string_lossy(), &name, name.clone())
                {
                    entry.global_index = self.photos.len();
                    photos.push(entry.global_index);
                    self.photos.push(entry);
                }
            }
        }
        let depth = if spec.recursive {
            "with subfolders"
        } else {
            "direct images"
        };
        let mut parts = Vec::new();
        if !spec.folders.is_empty() {
            parts.push(format!("{} folder(s), {depth}", spec.folders.len()));
        }
        if !spec.photos.is_empty() {
            parts.push(format!("{} picked image(s)", spec.photos.len()));
        }
        let mut section = FolderSection {
            heading: format!("Aggregate: {}", parts.join(" + ")),
            folder_path: AGGREGATE_PATH.to_string(),
            is_root: true,
            is_flattened: true,
            is_loading: loading,
            photo_indices: photos,
            child_dirs: Vec::new(),
            stamp: 0,
        };
        // Picked photos are not cached entries: their names make the stamp
        let mut ids = std::mem::take(&mut self.gathered);
        for &i in &section.photo_indices {
            let mut h = DefaultHasher::new();
            self.photos[i].file_path.hash(&mut h);
            self.photos[i].thumb_url.hash(&mut h);
            ids.push(h.finish());
        }
        section.stamp = stamp(&section, &ids);
        self.sections.push(section);
    }
}
