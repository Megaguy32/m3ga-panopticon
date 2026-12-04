//! Pure Rust core for recursive `ls -R` folder scanning, collapsible/selectable folders,
//! Gwenview-style multi-selection with undoable clear banner, expandable file tree,
//! safe clipboard file copy/move operations, 2D keyboard navigation, and persistent zoom.

use std::cmp::Ordering;
use std::collections::{HashMap, HashSet};
use std::env;
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::sync::Arc;

use crate::aggregates::AggregateBook;
use crate::filter::{Filter, FilterMode};
use crate::model::{
    folder_name, is_inside, join, Aggregate, InitialSelection, Place, AGGREGATE_PATH,
};
use crate::scan::Listing;

/// Percent-encode a filesystem path for safe use inside `image://thumb/<id>` & `image://full/<id>`.
pub fn percent_encode_path(path: &str) -> String {
    let mut out = String::with_capacity(path.len() + 16);
    for &b in path.as_bytes() {
        let keep = b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~' | b'/');
        if keep {
            out.push(b as char);
        } else {
            out.push('%');
            out.push(
                char::from_digit((b >> 4) as u32, 16)
                    .unwrap()
                    .to_ascii_uppercase(),
            );
            out.push(
                char::from_digit((b & 0x0f) as u32, 16)
                    .unwrap()
                    .to_ascii_uppercase(),
            );
        }
    }
    out
}

/// Natural human-friendly comparison (`img_2.png` < `img_10.png`, case-insensitive with exact tiebreak).
pub fn natural_cmp(a: &str, b: &str) -> Ordering {
    let ab = a.as_bytes();
    let bb = b.as_bytes();
    let (mut ia, mut ib) = (0usize, 0usize);

    while ia < ab.len() && ib < bb.len() {
        let ca = ab[ia];
        let cb = bb[ib];
        if ca.is_ascii_digit() && cb.is_ascii_digit() {
            let start_a = ia;
            let start_b = ib;
            while ia < ab.len() && ab[ia] == b'0' {
                ia += 1;
            }
            while ib < bb.len() && bb[ib] == b'0' {
                ib += 1;
            }
            let nz_a = ia;
            let nz_b = ib;
            while ia < ab.len() && ab[ia].is_ascii_digit() {
                ia += 1;
            }
            while ib < bb.len() && bb[ib].is_ascii_digit() {
                ib += 1;
            }
            let len_a = ia - nz_a;
            let len_b = ib - nz_b;
            match len_a.cmp(&len_b) {
                Ordering::Equal => {
                    for k in 0..len_a {
                        match ab[nz_a + k].cmp(&bb[nz_b + k]) {
                            Ordering::Equal => continue,
                            non_eq => return non_eq,
                        }
                    }
                    let total_a = ia - start_a;
                    let total_b = ib - start_b;
                    match total_b.cmp(&total_a) {
                        Ordering::Equal => {}
                        non_eq => return non_eq,
                    }
                }
                non_eq => return non_eq,
            }
        } else {
            let ch_a = a[ia..].chars().next().unwrap();
            let ch_b = b[ib..].chars().next().unwrap();
            let low_a = ch_a.to_lowercase();
            let low_b = ch_b.to_lowercase();
            match low_a.cmp(low_b) {
                Ordering::Equal => {
                    ia += ch_a.len_utf8();
                    ib += ch_b.len_utf8();
                }
                non_eq => return non_eq,
            }
        }
    }

    match ab.len().cmp(&bb.len()) {
        Ordering::Equal => a.cmp(b),
        non_eq => non_eq,
    }
}

#[derive(Clone, Debug)]
pub struct ChildDirItem {
    pub name: String,
    pub path: String,
    /// Still being read below, and no images found there yet
    pub loading: bool,
}

#[derive(Clone, Debug)]
pub struct PhotoEntry {
    pub global_index: usize,
    // Shared text: rebuilding the model copies entries without allocating
    pub file_name: Arc<str>,
    pub file_path: Arc<str>,
    pub folder_path: Arc<str>,
    pub rel_folder: Arc<str>,
    pub thumb_url: Arc<str>,
    pub full_url: Arc<str>,
}

/// The photo entries of one folder as last built, reused while its listing and
/// the options in `photo_cache_key` stay the same
pub struct CachedPhotos {
    pub listing: Arc<Listing>,
    pub base: String,
    pub entries: Arc<Vec<PhotoEntry>>,
    /// Unique to these entries: a section's stamp is made from it
    pub id: u64,
}

#[derive(Clone, Debug)]
pub struct FolderSection {
    pub heading: String,
    pub folder_path: String,
    pub is_root: bool,
    /// Shows the images of all its subfolders as its own.
    pub is_flattened: bool,
    pub is_loading: bool,
    pub photo_indices: Vec<usize>,
    pub child_dirs: Vec<ChildDirItem>,
    /// What it shows (heading, state, which photos, which subfolders), apart
    /// from where it sits: the grid reads again only sections whose stamp changed
    pub stamp: u64,
}

#[derive(Clone, Debug)]
pub enum ModelRow {
    Header {
        section_index: usize,
    },
    Photos {
        section_index: usize,
        photo_indices: Vec<usize>,
    },
}

/// How sections and their photos fall into rows of a given width
#[derive(Default)]
pub struct RowGrouping {
    pub rows: Vec<ModelRow>,
    pub section_header_rows: Vec<usize>,
    pub photo_positions: Vec<PhotoGridPos>,
    pub hidden_sections: Vec<bool>,
}

/// Groups `sections` into rows of `columns` photos; the photos of collapsed
/// folders, and the sections inside them, are left out
pub fn group_rows(
    sections: &[FolderSection],
    photo_count: usize,
    columns: usize,
    collapsed: &HashSet<String>,
) -> RowGrouping {
    let cols = columns.max(1);
    let mut g = RowGrouping::default();
    g.photo_positions
        .resize(photo_count, PhotoGridPos::default());
    // The outermost collapsed folder still open above the current section
    let mut folded: Option<(&str, usize)> = None;
    for (sec_idx, sec) in sections.iter().enumerate() {
        if let Some((folder, header_row)) = folded {
            if crate::model::is_inside(&sec.folder_path, folder) {
                // Hidden with its parent; scrolling to it lands on that header
                g.section_header_rows.push(header_row);
                g.hidden_sections.push(true);
                continue;
            }
            folded = None;
        }
        let header_row = g.rows.len();
        g.section_header_rows.push(header_row);
        g.hidden_sections.push(false);
        g.rows.push(ModelRow::Header {
            section_index: sec_idx,
        });
        if collapsed.contains(&sec.folder_path) {
            folded = Some((sec.folder_path.as_str(), header_row));
            continue;
        }
        for chunk in sec.photo_indices.chunks(cols) {
            let list_row = g.rows.len();
            for (col, &gidx) in chunk.iter().enumerate() {
                if let Some(pos) = g.photo_positions.get_mut(gidx) {
                    *pos = PhotoGridPos {
                        list_row,
                        header_row,
                        col,
                        visible: true,
                    };
                }
            }
            g.rows.push(ModelRow::Photos {
                section_index: sec_idx,
                photo_indices: chunk.to_vec(),
            });
        }
    }
    g
}

#[derive(Clone, Copy, Debug, Default)]
pub struct PhotoGridPos {
    pub list_row: usize,
    pub header_row: usize,
    pub col: usize,
    pub visible: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CursorTarget {
    None,
    Folder(usize), // section_index
    Photo(usize),  // global photo index
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NavMode {
    Normal, // Clear multi-selection (with undo banner if >=2), move cursor & select new item
    Ctrl,   // Move cursor ONLY without changing selection
    Shift,  // Range-select from anchor to new cursor
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ViewMode {
    Overview,
    Viewer,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ZoomMode {
    Fit,
    Explicit,
}

#[derive(Clone, Debug)]
pub struct Breadcrumb {
    pub label: String,
    pub path: String,
}

#[derive(Clone, Debug)]
pub struct TreeRow {
    pub name: String,
    pub path: String,
    pub rel_path: String,
    pub depth: i32,
    pub has_children: bool,
    pub is_expanded: bool,
    pub direct_photo_count: i32,
    /// True for the folder currently shown as the main pane's root.
    pub is_location: bool,
    pub is_loading: bool,
}

/// One Back/Forward step: a prime folder and how it looked when it was left.
#[derive(Clone, Debug)]
struct Location {
    root: String,
    aggregate: Option<Aggregate>,
    state: Option<ViewState>,
}

/// A prime folder exactly as it was left. Keeping the built model means that
/// Back / Forward show it at once, without listing or rebuilding anything.
#[derive(Clone, Debug)]
struct ViewState {
    collapsed: HashSet<String>,
    flattened: HashSet<String>,
    search_query: String,
    search_mode: FilterMode,
    sections: Vec<FolderSection>,
    photos: Vec<PhotoEntry>,
    selected_photos: HashSet<usize>,
    selected_folders: HashSet<String>,
    cursor: CursorTarget,
    anchor: CursorTarget,
    current_index: i32,
    initial: Option<InitialSelection>,
    tree_expanded: HashSet<String>,
    tree_current: Option<String>,
    tree_top: Option<String>,
    history: Vec<Selection>,
    history_at: usize,
    scroll: f64,
    /// Listing changes seen when the snapshot was taken.
    epoch: u64,
}

/// One step of the selection history: photo indices and folder paths.
pub type Selection = (HashSet<usize>, HashSet<String>);

const SELECTION_HISTORY_LIMIT: usize = 300;

/// Result of entering a folder from the tree.
#[derive(Debug, PartialEq, Eq)]
pub enum Activation {
    Nothing,
    /// Scrolled to a section (header row) below the prime folder.
    Scrolled(usize),
    /// The folder became the prime folder.
    Entered,
    /// Below the prime folder but holding no photos to scroll to.
    Empty,
}

pub struct AppCore {
    pub supported_exts: HashSet<String>,

    // Directory listings, gathered and taken in by background threads (see
    // intake.rs); `listings` and `loading_paths` are this thread's snapshot of them
    pub intake: crate::intake::Intake,
    pub listings: im::HashMap<Arc<str>, Arc<Listing>>,
    /// Listings have arrived that the model does not show yet
    pub refresh_pending: bool,
    /// A filter change is being built: when it arrives and nothing is selected, start at the top
    pub filter_reselect: bool,
    /// The first build after switching folders asks again for what it shows, since
    /// listings kept from an earlier visit may have gone stale
    pub reverify: bool,
    /// What builds carry over (empty subtrees, photo entries), shared with the
    /// worker threads that build, and the folders changed since the last build
    pub build_state: Arc<std::sync::Mutex<crate::builder::BuildState>>,
    pub dirty: crate::builder::Dirty,
    /// A build running on a worker thread, and its result once done
    pub build_rx: Option<std::sync::mpsc::Receiver<(crate::builder::Built, std::time::Duration)>>,
    /// The listing epoch of the build on screen; older results are thrown away
    pub applied_epoch: u64,
    /// Bumped whenever a file's revision changes (its thumbnail URL with it)
    pub revision_epoch: u64,
    pub last_refresh: Option<std::time::Instant>,
    pub refresh_cost: std::time::Duration,
    pub loading_paths: im::HashSet<Arc<str>>,
    /// Folders asked for (or vouched for by the watcher) during this load, as
    /// far as this thread knows: spares it the lock for those it asked before
    pub asked: HashSet<String>,
    /// Requests sent to the collector that its snapshot does not show yet
    pub listings_in_flight: bool,
    /// List directories on the spot instead (used by tests).
    pub blocking: bool,
    pub initial: Option<InitialSelection>,
    watched: HashSet<String>,
    /// Bumped whenever any listing changes.
    pub listing_epoch: u64,
    /// Bumped per file when it is modified, so its thumbnail is read again.
    pub revisions: HashMap<String, u32>,

    pub flattened_folders: HashSet<String>,
    pub aggregate: Option<Aggregate>,
    /// What had the focus when a rename was asked for
    pub rename_asked: Option<crate::rename::RenameHold>,
    /// The same under the new names, until all of it is on screen again
    pub renamed: Option<(crate::rename::RenameHold, std::time::Instant)>,
    pub rename_shown: bool,
    /// Sections hidden because an enclosing folder is collapsed.
    pub hidden_sections: Vec<bool>,

    pub root_path: String,
    pub recursive: bool,
    pub show_empty_folders: bool,
    pub show_hidden: bool,
    pub search_query: String,
    pub search_mode: FilterMode,

    pub sections: Vec<FolderSection>,
    pub photos: Vec<PhotoEntry>,
    pub rows: Vec<ModelRow>,
    pub photo_positions: Vec<PhotoGridPos>,
    pub section_header_rows: Vec<usize>,

    pub cell_size: i32,
    pub columns: usize,

    pub view_mode: ViewMode,
    pub cursor: CursorTarget,
    pub current_index: i32, // last focused/active photo index (used by Viewer & status bar)
    pub preferred_col: usize,

    // Collapsible folders (keyed by canonical folder_path)
    pub collapsed_folders: HashSet<String>,

    // Gwenview-style Multi-Selection (both photos AND folders!)
    pub selected_photos: HashSet<usize>,
    pub selected_folders: HashSet<String>,
    pub selection_anchor: CursorTarget,

    // Multi-selection cleared undo banner state & setting
    pub cleared_selection_banner_visible: bool,
    pub cleared_selection_count: usize,
    /// Every selection made in this prime folder, for undo / redo.
    pub selection_history: Vec<Selection>,
    selection_at: usize,
    /// Photo the cursor was on when collapsing a folder moved it to the header.
    collapse_return: HashMap<String, Place>,
    pub show_clear_selection_banner: bool,
    /// Selection as it was when the current rubber-band drag started.
    pub band_base: Option<(HashSet<usize>, HashSet<String>)>,

    /// Selection as it was when the current run of Shift selections started.
    pub shift_base: Option<(HashSet<usize>, HashSet<String>)>,

    // Expandable Left File Tree. Its top is the prime folder, or optionally "/".
    pub tree_top_is_fs_root: bool,
    /// A tree top raised above the prime folder from within the tree.
    tree_top_override: Option<String>,
    pub tree_root: String,
    pub tree_rows: Vec<TreeRow>,
    pub tree_expanded: HashSet<String>,
    pub tree_current_index: i32,

    /// The aggregates made so far (kept across sessions)
    pub aggregate_book: AggregateBook,

    // Directory history (Alt+Left / Alt+Right)
    history: Vec<Location>,
    history_pos: isize,
    /// Scroll position of the overview, as last reported by the view.
    pub view_scroll: f64,
    restore_scroll: Option<f64>,

    // Persistent Zoom & Pan state (NEVER resets on Left/Right navigation!)
    pub zoom_mode: ZoomMode,
    pub zoom_factor: f64,
    pub pan_norm_x: f64,
    pub pan_norm_y: f64,
    pub show_pixel_grid: bool,
}

impl AppCore {
    pub fn new(mut supported_exts: HashSet<String>) -> Self {
        for fallback in [
            "jpg", "jpeg", "png", "webp", "gif", "bmp", "tif", "tiff", "avif", "heic", "heif",
            "jxl", "qoi", "svg", "kra", "psd", "xcf", "exr", "hdr", "tga", "ico",
        ] {
            supported_exts.insert(fallback.to_string());
        }
        for excluded in ["pdf", "eps", "epsf", "epsi"] {
            supported_exts.remove(excluded);
        }

        Self {
            supported_exts,
            intake: crate::intake::Intake::default(),
            listings: im::HashMap::new(),
            refresh_pending: false,
            filter_reselect: false,
            reverify: false,
            build_state: Arc::default(),
            dirty: Arc::default(),
            build_rx: None,
            applied_epoch: 0,
            revision_epoch: 0,
            last_refresh: None,
            refresh_cost: std::time::Duration::ZERO,
            loading_paths: im::HashSet::new(),
            asked: HashSet::new(),
            listings_in_flight: false,
            blocking: false,
            initial: None,
            watched: HashSet::new(),
            listing_epoch: 0,
            revisions: HashMap::new(),
            flattened_folders: HashSet::new(),
            rename_asked: None,
            renamed: None,
            rename_shown: false,
            aggregate: None,
            hidden_sections: Vec::new(),
            root_path: String::new(),
            recursive: true,
            show_empty_folders: false,
            show_hidden: false,
            search_query: String::new(),
            search_mode: FilterMode::default(),
            sections: Vec::new(),
            photos: Vec::new(),
            rows: Vec::new(),
            photo_positions: Vec::new(),
            section_header_rows: Vec::new(),
            cell_size: 180,
            columns: 5,
            view_mode: ViewMode::Overview,
            cursor: CursorTarget::None,
            current_index: -1,
            preferred_col: 0,
            collapsed_folders: HashSet::new(),
            selected_photos: HashSet::new(),
            selected_folders: HashSet::new(),
            selection_anchor: CursorTarget::None,
            cleared_selection_banner_visible: false,
            cleared_selection_count: 0,
            selection_history: Vec::new(),
            selection_at: 0,
            collapse_return: HashMap::new(),
            show_clear_selection_banner: true,
            band_base: None,
            shift_base: None,
            tree_top_is_fs_root: false,
            tree_top_override: None,
            tree_root: String::new(),
            tree_rows: Vec::new(),
            tree_expanded: HashSet::new(),
            tree_current_index: 0,
            aggregate_book: AggregateBook::default(),
            history: Vec::new(),
            history_pos: -1,
            view_scroll: 0.0,
            restore_scroll: None,
            zoom_mode: ZoomMode::Fit,
            zoom_factor: 1.0,
            pan_norm_x: 0.5,
            pan_norm_y: 0.5,
            show_pixel_grid: false,
        }
    }

    pub fn init_target(&mut self, initial_target: Option<&str>) {
        self.load_initial_target(initial_target);
        // Start with the opened folder expanded in the tree.
        self.tree_expanded.insert(self.root_path.clone());
        self.rebuild_file_tree();
    }

    fn load_initial_target(&mut self, initial_target: Option<&str>) {
        if let Some(raw) = initial_target {
            if !raw.is_empty() {
                let p = PathBuf::from(raw);
                let resolved = fs::canonicalize(&p).unwrap_or_else(|_| {
                    env::current_dir()
                        .map(|cwd| cwd.join(&p))
                        .unwrap_or(p.clone())
                });
                if resolved.is_file() {
                    if let Some(parent) = resolved.parent() {
                        let parent_s = parent.to_string_lossy().to_string();
                        let file_s = resolved.to_string_lossy().to_string();
                        // That one folder is needed before the viewer can open.
                        let blocking = std::mem::replace(&mut self.blocking, true);
                        self.load_directory(&parent_s, true, Some(&file_s), None);
                        self.blocking = blocking;
                        if self.current_index >= 0 {
                            self.view_mode = ViewMode::Viewer;
                        }
                        return;
                    }
                } else if resolved.is_dir() {
                    let dir_s = resolved.to_string_lossy().to_string();
                    self.load_directory(&dir_s, true, None, None);
                    return;
                }
            }
        }

        let default_dir = env::var("HOME")
            .ok()
            .map(|h| PathBuf::from(h).join("Pictures"))
            .filter(|p| p.is_dir())
            .or_else(|| env::current_dir().ok())
            .unwrap_or_else(|| PathBuf::from("/"));
        let dir_s = fs::canonicalize(&default_dir)
            .unwrap_or(default_dir)
            .to_string_lossy()
            .to_string();
        self.load_directory(&dir_s, true, None, None);
    }

    pub fn root_name(&self) -> String {
        Path::new(&self.root_path)
            .file_name()
            .map(|s| s.to_string_lossy().to_string())
            .unwrap_or_else(|| "/".to_string())
    }

    pub fn can_go_up(&self) -> bool {
        if self.root_path.is_empty() {
            return false;
        }
        Path::new(&self.root_path).parent().is_some()
    }

    pub fn can_go_back(&self) -> bool {
        self.history_pos > 0
    }

    pub fn can_go_forward(&self) -> bool {
        self.history_pos >= 0 && (self.history_pos as usize) + 1 < self.history.len()
    }

    pub fn breadcrumbs(&self) -> Vec<Breadcrumb> {
        if self.root_path.is_empty() {
            return Vec::new();
        }
        let path = Path::new(&self.root_path);
        let mut out = Vec::new();
        let mut accum = PathBuf::new();
        for comp in path.components() {
            match comp {
                Component::RootDir => {
                    accum.push("/");
                    out.push(Breadcrumb {
                        label: "/".to_string(),
                        path: "/".to_string(),
                    });
                }
                Component::Normal(os) => {
                    accum.push(os);
                    out.push(Breadcrumb {
                        label: os.to_string_lossy().to_string(),
                        path: accum.to_string_lossy().to_string(),
                    });
                }
                _ => {}
            }
        }
        out
    }

    pub fn current_photo(&self) -> Option<&PhotoEntry> {
        if self.current_index >= 0 && (self.current_index as usize) < self.photos.len() {
            Some(&self.photos[self.current_index as usize])
        } else {
            None
        }
    }

    pub fn focused_folder_path(&self) -> Option<&str> {
        match self.cursor {
            CursorTarget::Folder(sec_idx) => {
                self.sections.get(sec_idx).map(|s| s.folder_path.as_str())
            }
            _ => None,
        }
    }

    /// The folder the cursor is under, which is where a paste would go.
    pub fn cursor_folder_path(&self) -> String {
        match self.cursor {
            CursorTarget::Folder(sec_idx) => self
                .sections
                .get(sec_idx)
                .map(|s| s.folder_path.clone())
                .unwrap_or_else(|| self.root_path.clone()),
            CursorTarget::Photo(gidx) => self
                .folder_over(gidx)
                .unwrap_or_else(|| self.root_path.clone()),
            CursorTarget::None => self.root_path.clone(),
        }
    }

    /// A photo's folder as the overview presents it: under a flattened folder,
    /// that folder; in an aggregate, where the file really is.
    fn folder_over(&self, gidx: usize) -> Option<String> {
        let photo = self.photos.get(gidx)?;
        let flattened = self
            .sections
            .iter()
            .filter(|s| s.is_flattened && s.folder_path != AGGREGATE_PATH)
            .find(|s| s.photo_indices.contains(&gidx));
        Some(flattened.map_or_else(|| photo.folder_path.to_string(), |s| s.folder_path.clone()))
    }

    pub fn total_selected_count(&self) -> usize {
        self.selected_photos.len() + self.selected_folders.len()
    }

    pub fn is_photo_selected(&self, gidx: usize) -> bool {
        self.selected_photos.contains(&gidx)
    }

    pub fn is_folder_selected(&self, folder_path: &str) -> bool {
        self.selected_folders.contains(folder_path)
    }

    pub fn is_folder_collapsed(&self, folder_path: &str) -> bool {
        self.collapsed_folders.contains(folder_path)
    }

    // ── Directory Loading & Recursive ls -R Scan ─────────────────────────────

    pub fn load_directory(
        &mut self,
        folder_path: &str,
        push_history: bool,
        select_file: Option<&str>,
        prefer_subpath: Option<&str>,
    ) -> bool {
        let candidate = PathBuf::from(folder_path);
        if !candidate.is_dir() {
            return false;
        }
        let norm_root = fs::canonicalize(&candidate)
            .unwrap_or(candidate)
            .to_string_lossy()
            .to_string();

        self.save_view_state();
        if push_history {
            self.push_history(&norm_root, None);
        }
        self.show_folder(norm_root, None, select_file, prefer_subpath);
        true
    }

    /// Switches the overview to a prime folder (or an aggregate within it). The
    /// switch is immediate; its contents appear as they are listed.
    fn show_folder(
        &mut self,
        root: String,
        aggregate: Option<Aggregate>,
        select_file: Option<&str>,
        prefer_subpath: Option<&str>,
    ) {
        // What has the focus carries over to the new prime folder, if it is there
        let kept = if select_file.is_none() {
            self.place_of(self.cursor)
        } else {
            None
        };
        self.selection_history.clear();
        self.selection_at = 0;
        self.sections.clear();
        self.photos.clear();
        self.tree_top_override = None;
        self.renamed = None;
        self.root_path = root.clone();
        self.aggregate = aggregate;
        // The filter stays: it belongs to the window, not to a folder
        self.cleared_selection_banner_visible = false;
        self.view_scroll = 0.0;
        self.restore_scroll = None;
        self.selected_photos.clear();
        self.selected_folders.clear();
        self.collapse_return.clear();
        self.cursor = CursorTarget::None;
        self.current_index = -1;
        // The first photo (or the one asked for) is selected as soon as it is certain which
        // that is; Ctrl+Home goes to the prime folder itself
        let kept_file = match &kept {
            Some(Place::Photo(path)) => Some(path.clone()),
            _ => None,
        };
        let kept_folder = match &kept {
            Some(Place::Folder(path)) => Some(path.clone()),
            _ => None,
        };
        self.initial = Some(InitialSelection {
            file: select_file.map(str::to_string).or(kept_file),
            folder: kept_folder,
            below: prefer_subpath.map(str::to_string),
        });
        self.invalidate_listings();
        if self.blocking || self.aggregate.is_some() {
            self.refresh_model();
        } else {
            // The first frame is the prime folder and empty space. Whatever is known of
            // the tree is built on a worker and arrives when ready, never before the frame.
            self.show_placeholder();
        }
        self.tree_expanded.insert(root.clone());
        self.reveal_in_tree(&root);
    }

    /// Just the prime folder's header, loading, and nothing else
    fn show_placeholder(&mut self) {
        self.sections = vec![FolderSection {
            heading: ".:".to_string(),
            folder_path: self.root_path.clone(),
            is_root: true,
            is_flattened: false,
            is_loading: true,
            photo_indices: Vec::new(),
            child_dirs: Vec::new(),
            stamp: 0,
        }];
        self.photos.clear();
        self.rebuild_rows();
        self.refresh_pending = true;
        self.reverify = true;
    }

    /// Opens a flat view of the selected images and folders (or of whatever the
    /// cursor is on), as a step that Back returns from.
    pub fn aggregate_selection(&mut self, recursive: bool) -> bool {
        let mut folders: Vec<String> = self
            .sections
            .iter()
            .filter(|s| self.selected_folders.contains(&s.folder_path))
            .map(|s| s.folder_path.clone())
            .collect();
        let mut picked: Vec<usize> = self.selected_photos.iter().copied().collect();
        picked.sort_unstable();
        let mut photos: Vec<String> = picked
            .into_iter()
            .filter_map(|i| self.photos.get(i))
            .map(|p| p.file_path.to_string())
            .collect();
        if folders.is_empty() && photos.is_empty() {
            match self.place_of(self.cursor) {
                Some(Place::Photo(path)) => photos.push(path),
                Some(Place::Folder(path)) => folders.push(path),
                None => {}
            }
        }
        folders.retain(|f| f != AGGREGATE_PATH);
        if folders.is_empty() && photos.is_empty() {
            return false;
        }
        let spec = Aggregate {
            photos,
            folders,
            recursive,
        };
        let root = self.root_path.clone();
        self.aggregate_book.add(&root, &spec);
        self.save_view_state();
        self.push_history(&root, Some(spec.clone()));
        self.view_mode = ViewMode::Overview;
        self.show_folder(root, Some(spec), None, None);
        true
    }

    /// Shows a saved aggregate again, as a step that Back returns from
    pub fn open_aggregate(&mut self, id: u64) -> bool {
        let Some(saved) = self.aggregate_book.get(id).cloned() else {
            return false;
        };
        if !Path::new(&saved.root).is_dir() {
            return false;
        }
        self.save_view_state();
        self.push_history(&saved.root, Some(saved.spec.clone()));
        self.view_mode = ViewMode::Overview;
        self.show_folder(saved.root, Some(saved.spec), None, None);
        true
    }

    /// The saved aggregate on show, if the view is one
    pub fn current_aggregate_id(&self) -> Option<u64> {
        let spec = self.aggregate.as_ref()?;
        self.aggregate_book.id_of(&self.root_path, spec)
    }

    fn push_history(&mut self, root: &str, aggregate: Option<Aggregate>) {
        let current = usize::try_from(self.history_pos)
            .ok()
            .and_then(|i| self.history.get(i));
        if current.is_some_and(|l| l.root == root && l.aggregate == aggregate) {
            return;
        }
        self.history
            .truncate((self.history_pos + 1).max(0) as usize);
        self.history.push(Location {
            root: root.to_string(),
            aggregate,
            state: None,
        });
        self.history_pos = (self.history.len() as isize) - 1;
    }

    fn save_view_state(&mut self) {
        let state = ViewState {
            collapsed: self.collapsed_folders.clone(),
            flattened: self.flattened_folders.clone(),
            search_query: self.search_query.clone(),
            search_mode: self.search_mode,
            sections: self.sections.clone(),
            photos: self.photos.clone(),
            selected_photos: self.selected_photos.clone(),
            selected_folders: self.selected_folders.clone(),
            cursor: self.cursor,
            anchor: self.selection_anchor,
            current_index: self.current_index,
            initial: self.initial.clone(),
            tree_expanded: self.tree_expanded.clone(),
            tree_current: self.tree_current_path().map(str::to_string),
            tree_top: self.tree_top_override.clone(),
            history: self.selection_history.clone(),
            history_at: self.selection_at,
            scroll: self.view_scroll,
            epoch: self.listing_epoch,
        };
        let (root, aggregate) = (&self.root_path, &self.aggregate);
        if let Some(entry) = usize::try_from(self.history_pos)
            .ok()
            .and_then(|i| self.history.get_mut(i))
            .filter(|l| &l.root == root && &l.aggregate == aggregate)
        {
            entry.state = Some(state);
        }
    }

    /// Puts a snapshot back on screen, then checks it against the disk quietly.
    fn show_snapshot(&mut self, root: String, aggregate: Option<Aggregate>, state: ViewState) {
        self.invalidate_listings();
        self.root_path = root;
        self.aggregate = aggregate;
        self.collapsed_folders = state.collapsed;
        self.flattened_folders = state.flattened;
        // The snapshot was built with the filter of its day; the filter now in force wins
        let stale =
            state.search_query != self.search_query || state.search_mode != self.search_mode;
        self.sections = state.sections;
        self.photos = state.photos;
        self.selected_photos = state.selected_photos;
        self.selected_folders = state.selected_folders;
        self.cursor = state.cursor;
        self.selection_anchor = state.anchor;
        self.current_index = state.current_index;
        self.initial = state.initial;
        self.shift_base = None;
        self.band_base = None;
        self.collapse_return.clear();
        self.cleared_selection_banner_visible = false;
        self.selection_history = state.history;
        self.selection_at = state.history_at;
        self.restore_scroll = Some(state.scroll);
        self.view_scroll = state.scroll;
        self.rebuild_rows();

        // Folders the watcher does not vouch for are read again in the background.
        let shown: Vec<String> = self
            .sections
            .iter()
            .map(|s| s.folder_path.clone())
            .filter(|p| p != AGGREGATE_PATH)
            .collect();
        for dir in shown {
            self.want(&dir);
        }
        if stale || state.epoch != self.listing_epoch || self.blocking {
            self.refresh_model();
        }
        self.tree_expanded = state.tree_expanded;
        self.tree_top_override = state.tree_top;
        self.rebuild_file_tree_selecting(state.tree_current);
    }

    /// The user acted, so whatever was still to be selected no longer applies.
    fn claim_cursor(&mut self) {
        self.initial = None;
        self.renamed = None;
    }

    /// The scroll position the view should return to after Back / Forward.
    pub fn take_restore_scroll(&mut self) -> Option<f64> {
        self.restore_scroll.take()
    }

    /// Lists everything shown again, keeping the selection.
    pub fn rescan_current_root(&mut self) {
        let seq = self.intake.next_seq();
        self.tell(crate::intake::Msg::ClearFresh { seq });
        self.build_state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .barren
            .clear();
        self.invalidate_listings();
        self.refresh_model();
        self.rebuild_file_tree();
    }

    // ── File Watching ────────────────────────────────────────────────────────

    /// Listed directories not handed to the watcher yet. Once watched, their
    /// listings are trusted until the watcher reports a change.
    ///
    /// Only folders that are shown (and the prime folder) are watched: a tree like
    /// the home folder has tens of thousands of folders without a single image.
    pub fn take_unwatched(&mut self, limit: usize) -> Vec<String> {
        let room = limit.saturating_sub(self.watched.len());
        let new: Vec<String> = self
            .sections
            .iter()
            .map(|s| s.folder_path.as_str())
            .chain(std::iter::once(self.root_path.as_str()))
            .filter(|d| {
                self.listings.contains_key(*d)
                    && !self.watched.contains(*d)
                    && !self.loading_paths.contains(*d)
            })
            .take(room)
            .map(str::to_string)
            .collect();
        if !new.is_empty() {
            self.watched.extend(new.iter().cloned());
            self.asked.extend(new.iter().cloned());
            let seq = self.intake.next_seq();
            self.tell(crate::intake::Msg::Fresh {
                dirs: new.clone(),
                seq,
            });
        }
        new
    }

    /// The watcher saw entries appear or disappear in `dir` (or `dir` itself go).
    /// `gone` was found by whoever noticed (off the interface thread: asking the disk
    /// here could hold up the keyboard on a slow mount).
    pub fn directory_changed(&mut self, dir: &str, gone: bool) -> bool {
        if !self.listings.contains_key(dir) {
            return false;
        }
        let seq = self.intake.next_seq();
        self.tell(crate::intake::Msg::Changed {
            dir: dir.to_string(),
            gone,
            seq,
        });
        self.asked.remove(dir);
        self.forget_barren(dir);
        if gone {
            self.watched.remove(dir);
            self.refresh_model();
            self.rebuild_file_tree();
            return true;
        }
        let epoch = self.listing_epoch;
        self.want(dir);
        // On the spot only when blocking; otherwise poll() delivers it.
        if self.blocking {
            self.refresh_model();
            self.rebuild_file_tree();
        }
        self.listing_epoch != epoch
    }

    /// A file was rewritten: its thumbnail has to be read again.
    pub fn file_changed(&mut self, path: &str) -> bool {
        if !self.photos.iter().any(|p| &*p.file_path == path) {
            return false;
        }
        *self.revisions.entry(path.to_string()).or_insert(0) += 1;
        self.revision_epoch += 1;
        let seq = self.intake.next_seq();
        self.tell(crate::intake::Msg::Touch { seq });
        self.refresh_model();
        true
    }

    pub fn toggle_show_hidden(&mut self) {
        self.show_hidden = !self.show_hidden;
        self.refresh_model();
        self.rebuild_file_tree();
    }

    pub fn set_columns(&mut self, columns: usize) -> bool {
        let columns = columns.max(1);
        if columns == self.columns {
            return false;
        }
        self.columns = columns;
        self.rebuild_rows();
        if let CursorTarget::Photo(gidx) = self.cursor {
            if let Some(pos) = self.photo_positions.get(gidx).filter(|p| p.visible) {
                self.preferred_col = pos.col;
            }
        }
        true
    }

    /// Swaps selected and unselected among what is shown.
    pub fn invert_selection(&mut self) -> bool {
        let before = (self.selected_photos.clone(), self.selected_folders.clone());
        if !self.select_all() {
            return false;
        }
        self.selected_photos.retain(|i| !before.0.contains(i));
        self.selected_folders.retain(|f| !before.1.contains(f));
        true
    }

    /// What a destructive command may act on: only what is explicitly selected,
    /// never the prime folder itself.
    pub fn deletable_paths(&self) -> Vec<String> {
        if self.total_selected_count() == 0 {
            return Vec::new();
        }
        let mut paths = self.selected_file_paths();
        paths.retain(|p| p != &self.root_path && p != AGGREGATE_PATH);
        paths
    }

    pub fn set_search_query(&mut self, query: &str) {
        if query == self.search_query {
            return;
        }
        self.search_query = query.to_string();
        self.apply_filter_change();
    }

    /// Shows the effect of a changed filter. In a big tree a build takes seconds, so it is
    /// made on a worker (the view keeps showing what it had, and the keyboard keeps working,
    /// until it arrives); a build made for a filter that has since changed is dropped.
    fn apply_filter_change(&mut self) {
        if self.blocking {
            self.refresh_model();
            // If the filter dropped everything selected, start over at the top.
            if self.total_selected_count() == 0 {
                self.initial = Some(InitialSelection::default());
                self.refresh_model();
            }
        } else {
            self.refresh_pending = true;
            self.filter_reselect = true;
        }
    }

    pub fn set_search_mode(&mut self, mode: FilterMode) {
        if mode == self.search_mode {
            return;
        }
        self.search_mode = mode;
        if self.search_query.trim().is_empty() {
            return;
        }
        self.apply_filter_change();
    }

    /// Why the filter text is not a valid pattern, if it is not
    pub fn search_error(&self) -> String {
        Filter::new(&self.search_query, self.search_mode)
            .error()
            .unwrap_or_default()
            .to_string()
    }

    pub fn toggle_recursive(&mut self) {
        self.recursive = !self.recursive;
        self.refresh_model();
        self.rebuild_file_tree();
    }

    pub fn toggle_show_empty_folders(&mut self) {
        self.show_empty_folders = !self.show_empty_folders;
        self.refresh_model();
        self.rebuild_file_tree();
    }

    /// Flattens `folder_path`; with an empty path, every selected folder, or else
    /// the folder under the cursor.
    pub fn toggle_flattened(&mut self, folder_path: &str) -> bool {
        if folder_path.is_empty() {
            let mut targets: Vec<String> = self.selected_folders.iter().cloned().collect();
            if targets.is_empty() {
                targets.push(self.cursor_folder_path());
            }
            targets.sort();
            let mut changed = false;
            for folder in targets.iter().filter(|f| !f.is_empty()) {
                changed |= self.toggle_flattened(folder);
            }
            return changed;
        }
        if folder_path == AGGREGATE_PATH {
            return false;
        }
        // The folder whose header has the cursor, to find the place again
        let on_folder = match self.cursor {
            CursorTarget::Folder(i) => self.sections.get(i).map(|s| s.folder_path.clone()),
            _ => None,
        };
        let on_selected = on_folder
            .as_ref()
            .is_some_and(|f| self.selected_folders.contains(f));
        if !self.flattened_folders.remove(folder_path) {
            self.flattened_folders.insert(folder_path.to_string());
        }
        // Folders that vanish into the flat view cannot stay selected on their own.
        self.collapse_return.clear();
        self.refresh_model();
        let shown: HashSet<&str> = self
            .sections
            .iter()
            .map(|s| s.folder_path.as_str())
            .collect();
        let gone: Vec<String> = self
            .selected_folders
            .iter()
            .filter(|f| !shown.contains(f.as_str()))
            .cloned()
            .collect();
        for folder in gone {
            self.selected_folders.remove(&folder);
        }
        let flat = self
            .sections
            .iter()
            .position(|s| s.folder_path == folder_path);
        // A header that is gone, swallowed by the flat view or a folder without
        // photos of its own unflattened: the cursor goes to what was under it
        let lost = on_folder.filter(|was| self.sections.iter().all(|s| &s.folder_path != was));
        if let Some(was) = lost {
            let under = self
                .photos
                .iter()
                .position(|p| Path::new(&*p.folder_path).starts_with(&was));
            if let Some(idx) = under {
                self.cursor = CursorTarget::Photo(idx);
                self.current_index = idx as i32;
                self.selection_anchor = self.cursor;
                if on_selected {
                    self.selected_photos.insert(idx);
                }
                if let Some(pos) = self.photo_positions.get(idx) {
                    self.preferred_col = pos.col;
                }
                return true;
            }
        }
        if let Some(sec) = flat {
            if !matches!(self.cursor, CursorTarget::Photo(_)) {
                self.cursor = CursorTarget::Folder(sec);
            }
        }
        true
    }

    pub fn rebuild_rows(&mut self) {
        let grouped = group_rows(
            &self.sections,
            self.photos.len(),
            self.columns,
            &self.collapsed_folders,
        );
        self.set_rows(grouped);
    }

    pub fn set_rows(&mut self, grouped: RowGrouping) {
        self.rows = grouped.rows;
        self.section_header_rows = grouped.section_header_rows;
        self.photo_positions = grouped.photo_positions;
        self.hidden_sections = grouped.hidden_sections;
    }

    // ── Expandable Left File Tree ────────────────────────────────────────────

    /// The tree starts at the prime folder unless "/" is pinned as its top.
    fn ensure_tree_root(&mut self) {
        let wanted = if self.tree_top_is_fs_root {
            "/"
        } else {
            self.tree_top_override.as_deref().unwrap_or(&self.root_path)
        };
        if self.tree_root != wanted {
            self.tree_root = wanted.to_string();
            self.tree_expanded.insert(self.tree_root.clone());
        }
    }

    /// Alt+Up in the tree: shows one more level above, leaving the prime folder alone.
    pub fn tree_raise_top(&mut self) -> bool {
        if self.tree_top_is_fs_root {
            return false;
        }
        let Some(parent) = Path::new(&self.tree_root)
            .parent()
            .map(|p| p.to_string_lossy().to_string())
        else {
            return false;
        };
        self.tree_expanded.insert(self.tree_root.clone());
        self.tree_expanded.insert(parent.clone());
        self.tree_top_override = Some(parent);
        self.rebuild_file_tree();
        true
    }

    /// Alt+Down in the tree: the top steps back down toward the current entry,
    /// never past the prime folder.
    pub fn tree_lower_top(&mut self) -> bool {
        let Some(top) = self.tree_top_override.clone() else {
            return false;
        };
        let top = Path::new(&top);
        let toward = self
            .tree_current_path()
            .map(PathBuf::from)
            .filter(|p| p.starts_with(top) && p != top)
            .unwrap_or_else(|| PathBuf::from(&self.root_path));
        let Some(step) = toward
            .strip_prefix(top)
            .ok()
            .and_then(|rest| rest.components().next())
            .map(|c| top.join(c).to_string_lossy().to_string())
        else {
            return false;
        };
        let at_prime = step == self.root_path;
        // Off the way to the prime folder the top would hide it.
        if !Path::new(&self.root_path).starts_with(&step) {
            return false;
        }
        self.tree_top_override = (!at_prime).then(|| step.clone());
        self.tree_expanded.insert(step);
        self.rebuild_file_tree();
        true
    }

    pub fn set_tree_top_is_fs_root(&mut self, pinned: bool) {
        self.tree_top_is_fs_root = pinned;
        let root = self.root_path.clone();
        if !root.is_empty() {
            self.reveal_in_tree(&root);
        }
    }

    /// Expands the ancestors of `path` and makes it the current tree entry.
    pub fn reveal_in_tree(&mut self, path: &str) {
        self.ensure_tree_root();
        for ancestor in Path::new(path).ancestors().skip(1) {
            if !ancestor.starts_with(&self.tree_root) {
                break;
            }
            self.tree_expanded
                .insert(ancestor.to_string_lossy().to_string());
        }
        self.rebuild_file_tree_selecting(Some(path.to_string()));
    }

    pub fn tree_current_path(&self) -> Option<&str> {
        usize::try_from(self.tree_current_index)
            .ok()
            .and_then(|i| self.tree_rows.get(i))
            .map(|r| r.path.as_str())
    }

    pub fn rebuild_file_tree(&mut self) {
        let prev = self.tree_current_path().map(str::to_string);
        self.rebuild_file_tree_selecting(prev);
    }

    fn rebuild_file_tree_selecting(&mut self, select: Option<String>) {
        self.tree_rows.clear();
        if self.root_path.is_empty() {
            self.tree_current_index = -1;
            return;
        }
        self.ensure_tree_root();

        let tree_root = self.tree_root.clone();
        self.build_tree_recursive(&tree_root, ".", 0);

        // Select the wanted entry, or its nearest visible ancestor if it was collapsed away.
        let found = select.as_deref().and_then(|wanted| {
            Path::new(wanted)
                .ancestors()
                .find_map(|a| self.tree_rows.iter().position(|r| Path::new(&r.path) == a))
        });
        self.tree_current_index = match found {
            Some(pos) => pos as i32,
            None if self.tree_rows.is_empty() => -1,
            None => 0,
        };
    }

    fn build_tree_recursive(&mut self, dir: &str, rel_path: &str, depth: i32) {
        self.want(dir);
        let listing = self.listings.get(dir);
        let direct_photos = listing.map_or(0, |l| l.photos.len()) as i32;
        let mut subdirs: Vec<String> = listing
            .map(|l| l.subdirs.clone())
            .unwrap_or_default()
            .into_iter()
            .filter(|n| self.show_hidden || !n.starts_with('.'))
            .collect();

        // The child leading to the prime folder is listed even if hidden or not yet read.
        if let Some(needed) = Path::new(&self.root_path)
            .strip_prefix(dir)
            .ok()
            .and_then(|rest| rest.components().next())
            .map(|c| c.as_os_str().to_string_lossy().to_string())
        {
            if !subdirs.contains(&needed) {
                subdirs.push(needed);
                subdirs.sort_by(|a, b| natural_cmp(a, b));
            }
        }

        let has_children = !subdirs.is_empty();
        let is_expanded = has_children && self.tree_expanded.contains(dir);
        self.tree_rows.push(TreeRow {
            name: folder_name(dir),
            path: dir.to_string(),
            rel_path: rel_path.to_string(),
            depth,
            has_children,
            is_expanded,
            direct_photo_count: direct_photos,
            is_location: dir == self.root_path,
            is_loading: self.is_unlisted(dir),
        });

        if is_expanded {
            for name in subdirs {
                let child_rel = if rel_path == "." {
                    format!("./{name}")
                } else {
                    format!("{rel_path}/{name}")
                };
                self.build_tree_recursive(&join(dir, &name), &child_rel, depth + 1);
            }
        }
    }

    pub fn tree_move_up(&mut self) -> bool {
        if self.tree_current_index > 0 {
            self.tree_current_index -= 1;
            true
        } else {
            false
        }
    }

    pub fn tree_move_down(&mut self) -> bool {
        if self.tree_current_index >= 0
            && (self.tree_current_index as usize) + 1 < self.tree_rows.len()
        {
            self.tree_current_index += 1;
            true
        } else {
            false
        }
    }

    pub fn tree_select_row(&mut self, row: i32) -> bool {
        if row >= 0 && (row as usize) < self.tree_rows.len() {
            self.tree_current_index = row;
            true
        } else {
            false
        }
    }

    pub fn tree_toggle_expand(&mut self, row: i32) -> bool {
        let Some(tr) = self.tree_rows.get(row.max(0) as usize) else {
            return false;
        };
        if !tr.has_children {
            return false;
        }
        let path = tr.path.clone();
        if self.tree_expanded.contains(&path) {
            self.tree_expanded.remove(&path);
        } else {
            self.tree_expanded.insert(path);
        }
        self.rebuild_file_tree();
        true
    }

    pub fn tree_expand_or_enter(&mut self) -> bool {
        let idx = self.tree_current_index.max(0) as usize;
        let Some(tr) = self.tree_rows.get(idx) else {
            return false;
        };
        if tr.has_children && !tr.is_expanded {
            let path = tr.path.clone();
            self.tree_expanded.insert(path);
            self.rebuild_file_tree();
            return true;
        }
        if idx + 1 < self.tree_rows.len() && self.tree_rows[idx + 1].depth > tr.depth {
            self.tree_current_index = (idx + 1) as i32;
            return true;
        }
        false
    }

    pub fn tree_collapse_or_parent(&mut self) -> bool {
        let idx = self.tree_current_index.max(0) as usize;
        let Some(tr) = self.tree_rows.get(idx) else {
            return false;
        };
        if tr.has_children && tr.is_expanded {
            let path = tr.path.clone();
            self.tree_expanded.remove(&path);
            self.rebuild_file_tree();
            return true;
        }
        let my_depth = tr.depth;
        if my_depth > 0 {
            for p in (0..idx).rev() {
                if self.tree_rows[p].depth < my_depth {
                    self.tree_current_index = p as i32;
                    return true;
                }
            }
        }
        false
    }

    fn tree_row_path(&mut self, row: i32) -> Option<String> {
        let path = usize::try_from(row)
            .ok()
            .and_then(|i| self.tree_rows.get(i))
            .map(|r| r.path.clone())?;
        self.tree_current_index = row;
        Some(path)
    }

    /// Single click: focus the entry and, if it lies below the prime folder, scroll to it.
    pub fn tree_click_row(&mut self, row: i32) -> Activation {
        let Some(path) = self.tree_row_path(row) else {
            return Activation::Nothing;
        };
        match self.scroll_to_folder(&path) {
            Some(hrow) => Activation::Scrolled(hrow),
            None => Activation::Nothing,
        }
    }

    /// Entering an entry (Enter / double click): scroll to it if it is shown below
    /// the prime folder, otherwise make it the prime folder.
    pub fn tree_activate_row(&mut self, row: i32) -> Activation {
        let Some(path) = self.tree_row_path(row) else {
            return Activation::Nothing;
        };
        if let Some(hrow) = self.scroll_to_folder(&path) {
            return Activation::Scrolled(hrow);
        }
        let below = Path::new(&path).starts_with(&self.root_path);
        if self.aggregate.is_none() && below && (self.recursive || path == self.root_path) {
            return if self.is_loading() {
                Activation::Nothing
            } else {
                Activation::Empty
            };
        }
        if self.load_directory(&path, true, None, None) {
            self.view_mode = ViewMode::Overview;
            Activation::Entered
        } else {
            Activation::Nothing
        }
    }

    /// Focuses the first section at or below `path`, if `path` is below the prime folder.
    fn scroll_to_folder(&mut self, path: &str) -> Option<usize> {
        if !Path::new(path).starts_with(&self.root_path) {
            return None;
        }
        // A folder inside a flattened one is shown as part of it.
        let sec_idx = self
            .sections
            .iter()
            .position(|s| Path::new(&s.folder_path).starts_with(path))
            .or_else(|| {
                self.sections
                    .iter()
                    .position(|s| s.is_flattened && is_inside(path, &s.folder_path))
            })?;
        // Open whatever is collapsed around it, so that it can be seen.
        let around: Vec<String> = self
            .collapsed_folders
            .iter()
            .filter(|f| is_inside(&self.sections[sec_idx].folder_path, f))
            .cloned()
            .collect();
        if !around.is_empty() {
            for folder in around {
                self.collapsed_folders.remove(&folder);
            }
            self.rebuild_rows();
        }
        self.view_mode = ViewMode::Overview;
        self.apply_cursor_with_mode(CursorTarget::Folder(sec_idx), NavMode::Normal, false);
        self.section_header_rows.get(sec_idx).copied()
    }

    // ── Cursor, Selection & Undoable Clear Banner ────────────────────────────

    pub fn current_list_and_header_rows(&self) -> Option<(usize, usize)> {
        match self.cursor {
            CursorTarget::Photo(gidx) => {
                let pos = self.photo_positions.get(gidx)?;
                if pos.visible {
                    Some((pos.list_row, pos.header_row))
                } else {
                    // Photo's folder is collapsed -> return its section header row
                    let folder_path = &self.photos[gidx].folder_path;
                    let sec_idx = self
                        .sections
                        .iter()
                        .position(|s| s.folder_path.as_str() == &**folder_path)?;
                    let hrow = *self.section_header_rows.get(sec_idx)?;
                    Some((hrow, hrow))
                }
            }
            CursorTarget::Folder(sec_idx) => {
                let hrow = *self.section_header_rows.get(sec_idx)?;
                Some((hrow, hrow))
            }
            CursorTarget::None => None,
        }
    }

    /// Linear ordered list of all currently visible selectable targets (headers & visible photos).
    fn visible_targets_in_order(&self) -> Vec<CursorTarget> {
        let mut out = Vec::with_capacity(self.sections.len() + self.photos.len());
        for row in &self.rows {
            match row {
                ModelRow::Header { section_index } => {
                    out.push(CursorTarget::Folder(*section_index));
                }
                ModelRow::Photos { photo_indices, .. } => {
                    for &gidx in photo_indices {
                        out.push(CursorTarget::Photo(gidx));
                    }
                }
            }
        }
        out
    }

    fn clear_selection_with_banner(&mut self) {
        let prev_count = self.total_selected_count();
        if prev_count >= 2 {
            // The history needs the selection being cleared, to offer it again.
            self.record_selection();
            self.cleared_selection_count = prev_count;
            if self.show_clear_selection_banner {
                self.cleared_selection_banner_visible = true;
            }
        }
        self.selected_photos.clear();
        self.selected_folders.clear();
        self.shift_base = None;
    }

    /// Esc: drops the selection but leaves the cursor where it is.
    pub fn unselect(&mut self) -> bool {
        self.claim_cursor();
        if self.total_selected_count() == 0 {
            return false;
        }
        self.clear_selection_with_banner();
        true
    }

    fn select_target(&mut self, target: CursorTarget) {
        match target {
            CursorTarget::Photo(gidx) => {
                self.selected_photos.insert(gidx);
            }
            CursorTarget::Folder(sec_idx) => {
                if let Some(sec) = self.sections.get(sec_idx) {
                    self.selected_folders.insert(sec.folder_path.clone());
                }
            }
            CursorTarget::None => {}
        }
    }

    fn apply_cursor_with_mode(
        &mut self,
        new_target: CursorTarget,
        mode: NavMode,
        update_preferred_col: bool,
    ) {
        self.claim_cursor();
        self.collapse_return.clear();
        match mode {
            NavMode::Normal => {
                self.clear_selection_with_banner();
                self.cursor = new_target;
                self.select_target(new_target);
                self.selection_anchor = new_target;
            }
            NavMode::Ctrl => {
                // Move cursor WITHOUT altering selection!
                self.shift_base = None;
                self.cursor = new_target;
            }
            NavMode::Shift => {
                // Additive: a new Shift run adds its range to what is already selected.
                self.cleared_selection_banner_visible = false;
                if self.shift_base.is_none() {
                    self.shift_base =
                        Some((self.selected_photos.clone(), self.selected_folders.clone()));
                    self.selection_anchor = self.cursor;
                }
                if self.selection_anchor == CursorTarget::None {
                    self.selection_anchor = new_target;
                }
                let anchor = self.selection_anchor;
                self.cursor = new_target;

                if let Some((photos, folders)) = &self.shift_base {
                    self.selected_photos = photos.clone();
                    self.selected_folders = folders.clone();
                }
                let order = self.visible_targets_in_order();
                let pos_a = order.iter().position(|t| *t == anchor);
                let pos_b = order.iter().position(|t| *t == new_target);
                if let (Some(a), Some(b)) = (pos_a, pos_b) {
                    let (lo, hi) = if a <= b { (a, b) } else { (b, a) };
                    for &t in &order[lo..=hi] {
                        self.select_target(t);
                    }
                } else {
                    self.select_target(new_target);
                }
            }
        }

        if let CursorTarget::Photo(gidx) = new_target {
            self.current_index = gidx as i32;
            if update_preferred_col {
                if let Some(pos) = self.photo_positions.get(gidx) {
                    if pos.visible {
                        self.preferred_col = pos.col;
                    }
                }
            }
        }
    }

    pub fn toggle_cursor_selection(&mut self) -> bool {
        self.claim_cursor();
        self.shift_base = None;
        self.cleared_selection_banner_visible = false;
        match self.cursor {
            CursorTarget::Photo(gidx) => {
                if !self.selected_photos.remove(&gidx) {
                    self.selected_photos.insert(gidx);
                }
                self.selection_anchor = CursorTarget::Photo(gidx);
                true
            }
            CursorTarget::Folder(sec_idx) => {
                if let Some(sec) = self.sections.get(sec_idx) {
                    let fp = sec.folder_path.clone();
                    if !self.selected_folders.remove(&fp) {
                        self.selected_folders.insert(fp);
                    }
                    self.selection_anchor = CursorTarget::Folder(sec_idx);
                    return true;
                }
                false
            }
            CursorTarget::None => false,
        }
    }

    pub fn toggle_photo_selection(&mut self, idx: i32) -> bool {
        if idx < 0 || (idx as usize) >= self.photos.len() {
            return false;
        }
        let gidx = idx as usize;
        self.claim_cursor();
        self.collapse_return.clear();
        self.shift_base = None;
        self.cleared_selection_banner_visible = false;
        if !self.selected_photos.remove(&gidx) {
            self.selected_photos.insert(gidx);
        }
        self.cursor = CursorTarget::Photo(gidx);
        self.current_index = idx;
        self.selection_anchor = CursorTarget::Photo(gidx);
        if let Some(pos) = self.photo_positions.get(gidx) {
            if pos.visible {
                self.preferred_col = pos.col;
            }
        }
        true
    }

    pub fn toggle_folder_selection(&mut self, folder_path: &str) -> bool {
        let Some(sec_idx) = self
            .sections
            .iter()
            .position(|s| s.folder_path == folder_path)
        else {
            return false;
        };
        self.claim_cursor();
        self.collapse_return.clear();
        self.shift_base = None;
        self.cleared_selection_banner_visible = false;
        if !self.selected_folders.remove(folder_path) {
            self.selected_folders.insert(folder_path.to_string());
        }
        self.cursor = CursorTarget::Folder(sec_idx);
        self.selection_anchor = CursorTarget::Folder(sec_idx);
        true
    }

    pub fn click_photo(&mut self, idx: i32, mode: NavMode) -> bool {
        if idx < 0 || (idx as usize) >= self.photos.len() {
            return false;
        }
        let gidx = idx as usize;
        match mode {
            NavMode::Ctrl => self.toggle_photo_selection(idx),
            NavMode::Shift => {
                self.apply_cursor_with_mode(CursorTarget::Photo(gidx), NavMode::Shift, true);
                true
            }
            NavMode::Normal => {
                self.apply_cursor_with_mode(CursorTarget::Photo(gidx), NavMode::Normal, true);
                true
            }
        }
    }

    pub fn click_folder(&mut self, folder_path: &str, mode: NavMode) -> bool {
        let Some(sec_idx) = self
            .sections
            .iter()
            .position(|s| s.folder_path == folder_path)
        else {
            return false;
        };
        match mode {
            NavMode::Ctrl => self.toggle_folder_selection(folder_path),
            NavMode::Shift => {
                self.apply_cursor_with_mode(CursorTarget::Folder(sec_idx), NavMode::Shift, false);
                true
            }
            NavMode::Normal => {
                self.apply_cursor_with_mode(CursorTarget::Folder(sec_idx), NavMode::Normal, false);
                true
            }
        }
    }

    /// Brings the cursor to a photo and leaves the selection as it is.
    pub fn focus_photo(&mut self, idx: i32) -> bool {
        if idx < 0 || (idx as usize) >= self.photos.len() {
            return false;
        }
        self.apply_cursor_with_mode(CursorTarget::Photo(idx as usize), NavMode::Ctrl, true);
        true
    }

    /// The same for a folder.
    pub fn focus_folder(&mut self, folder_path: &str) -> bool {
        let Some(sec_idx) = self
            .sections
            .iter()
            .position(|s| s.folder_path == folder_path)
        else {
            return false;
        };
        self.apply_cursor_with_mode(CursorTarget::Folder(sec_idx), NavMode::Ctrl, false);
        true
    }

    // ── Selection History ────────────────────────────────────────────────────

    /// Adds the current selection to the history if it changed. Nothing is ever
    /// discarded: changing the selection after an undo first re-appends the point
    /// that was undone to, so the undone steps stay reachable.
    pub fn record_selection(&mut self) {
        if self.band_base.is_some() {
            return; // a drag counts once, when it ends
        }
        if self.initial.is_some() {
            return; // still loading: nothing has been chosen yet
        }
        let current: Selection = (self.selected_photos.clone(), self.selected_folders.clone());
        match self.selection_history.get(self.selection_at) {
            Some(known) if *known == current => return,
            Some(known) if self.selection_at + 1 < self.selection_history.len() => {
                let branch_point = known.clone();
                self.selection_history.push(branch_point);
            }
            _ => {}
        }
        self.selection_history.push(current);
        let excess = self
            .selection_history
            .len()
            .saturating_sub(SELECTION_HISTORY_LIMIT);
        self.selection_history.drain(..excess);
        self.selection_at = self.selection_history.len() - 1;
    }

    pub fn undo_selection(&mut self) -> bool {
        self.record_selection();
        self.selection_at > 0 && self.show_selection(self.selection_at - 1)
    }

    pub fn redo_selection(&mut self) -> bool {
        self.record_selection();
        self.show_selection(self.selection_at + 1)
    }

    fn show_selection(&mut self, at: usize) -> bool {
        let Some((photos, folders)) = self.selection_history.get(at).cloned() else {
            return false;
        };
        self.selection_at = at;
        self.selected_photos = photos;
        self.selected_folders = folders;
        self.shift_base = None;
        self.cleared_selection_banner_visible = false;
        true
    }

    pub fn dismiss_cleared_banner(&mut self) {
        self.cleared_selection_banner_visible = false;
    }

    pub fn set_show_clear_selection_banner(&mut self, show: bool) {
        self.show_clear_selection_banner = show;
        if !show {
            self.cleared_selection_banner_visible = false;
        }
    }

    // ── Collapsible Folders (Alt+' and chevron click) ────────────────────────

    pub fn toggle_folder_collapsed(&mut self, folder_path: &str) -> bool {
        if !self.sections.iter().any(|s| s.folder_path == folder_path) {
            return false;
        }
        let collapse = !self.collapsed_folders.contains(folder_path);
        self.set_collapsed(folder_path, collapse);
        self.rebuild_rows();
        true
    }

    /// Collapsing over the cursor parks it on the header; expanding again puts it
    /// back, unless it was moved in the meantime.
    fn set_collapsed(&mut self, folder_path: &str, collapse: bool) {
        let Some(sec_idx) = self
            .sections
            .iter()
            .position(|s| s.folder_path == folder_path)
        else {
            return;
        };
        if collapse {
            self.collapsed_folders.insert(folder_path.to_string());
            // Anything under the cursor that this hides: its own images, or
            // whatever belongs to a folder further down.
            let hidden = match self.cursor {
                CursorTarget::Photo(gidx) => {
                    self.sections[sec_idx].photo_indices.contains(&gidx)
                        || self
                            .photos
                            .get(gidx)
                            .is_some_and(|p| is_inside(&p.folder_path, folder_path))
                }
                CursorTarget::Folder(other) => self
                    .sections
                    .get(other)
                    .is_some_and(|s| is_inside(&s.folder_path, folder_path)),
                CursorTarget::None => false,
            };
            if hidden {
                if let Some(place) = self.place_of(self.cursor) {
                    self.collapse_return.insert(folder_path.to_string(), place);
                }
                self.cursor = CursorTarget::Folder(sec_idx);
            }
        } else {
            self.collapsed_folders.remove(folder_path);
            if let Some(place) = self.collapse_return.remove(folder_path) {
                if self.cursor == CursorTarget::Folder(sec_idx) {
                    if let Some(target) = self.target_of(&place) {
                        self.cursor = target;
                        if let CursorTarget::Photo(gidx) = target {
                            self.current_index = gidx as i32;
                        }
                    }
                }
            }
        }
    }

    /// `Alt+'`: toggles collapse/expand of all selected folders, or if none are selected,
    /// the folder that the cursor is currently on/under!
    pub fn toggle_collapse_selected_or_current(&mut self) -> bool {
        if !self.selected_folders.is_empty() {
            let targets: Vec<String> = self.selected_folders.iter().cloned().collect();
            let any_expanded = targets
                .iter()
                .any(|fp| !self.collapsed_folders.contains(fp));
            for fp in &targets {
                self.set_collapsed(fp, any_expanded);
            }
            self.rebuild_rows();
            return true;
        }

        let target_folder = self.cursor_folder_path();
        if target_folder.is_empty() {
            return false;
        }
        self.toggle_folder_collapsed(&target_folder)
    }

    /// `Alt+Shift+'`: opens every selected folder that is collapsed, or the one under the
    /// cursor when none is selected. It never collapses anything.
    pub fn expand_selected_or_current(&mut self) -> bool {
        let mut targets: Vec<String> = if self.selected_folders.is_empty() {
            vec![self.cursor_folder_path()]
        } else {
            self.selected_folders.iter().cloned().collect()
        };
        targets.retain(|f| self.collapsed_folders.contains(f));
        if targets.is_empty() {
            return false;
        }
        // Outermost first, so that a header is back in view before the ones inside it
        targets.sort();
        for folder in &targets {
            self.set_collapsed(folder, false);
        }
        self.rebuild_rows();
        true
    }

    /// Ctrl+A: every photo shown in the overview (collapsed folders stay out).
    pub fn select_all(&mut self) -> bool {
        self.claim_cursor();
        self.shift_base = None;
        let photos: HashSet<usize> = (0..self.photos.len())
            .filter(|&i| self.photo_positions.get(i).is_some_and(|p| p.visible))
            .collect();
        // The prime folder itself is what we are inside, not one of its items.
        let folders: HashSet<String> = self
            .sections
            .iter()
            .zip(&self.hidden_sections)
            .filter(|(s, hidden)| !s.is_root && !**hidden)
            .map(|(s, _)| s.folder_path.clone())
            .collect();
        if photos.is_empty() && folders.is_empty() {
            return false;
        }
        self.cleared_selection_banner_visible = false;
        self.selected_photos = photos;
        self.selected_folders = folders;
        true
    }

    // ── Rubber-Band (Click-Drag) Selection ───────────────────────────────────

    pub fn begin_band(&mut self) {
        self.claim_cursor();
        self.record_selection();
        self.shift_base = None;
        self.cleared_selection_banner_visible = false;
        self.band_base = Some((self.selected_photos.clone(), self.selected_folders.clone()));
    }

    /// `mode`: 0 replaces the selection, 1 (Shift) adds to it, 2 (Ctrl) toggles.
    /// Returns true if the selection changed.
    pub fn update_band(
        &mut self,
        covered: &[usize],
        covered_folders: &[String],
        mode: i32,
    ) -> bool {
        let Some((base_photos, base_folders)) = &self.band_base else {
            return false;
        };
        let band: HashSet<usize> = covered
            .iter()
            .copied()
            .filter(|&i| i < self.photos.len())
            .collect();
        let folder_band: HashSet<String> = covered_folders.iter().cloned().collect();
        let (photos, folders) = match mode {
            1 => (
                base_photos.union(&band).copied().collect(),
                base_folders.union(&folder_band).cloned().collect(),
            ),
            2 => (
                base_photos.symmetric_difference(&band).copied().collect(),
                base_folders
                    .symmetric_difference(&folder_band)
                    .cloned()
                    .collect(),
            ),
            _ => (band, folder_band),
        };
        if photos == self.selected_photos && folders == self.selected_folders {
            return false;
        }
        self.selected_photos = photos;
        self.selected_folders = folders;
        true
    }

    /// Finishes the drag; `last` is the covered photo the cursor should land on.
    pub fn end_band(&mut self, mode: i32, last: i32) {
        let Some((base_photos, base_folders)) = self.band_base.take() else {
            return;
        };
        if let Some(gidx) = usize::try_from(last)
            .ok()
            .filter(|&i| i < self.photos.len())
        {
            self.collapse_return.clear();
            self.cursor = CursorTarget::Photo(gidx);
            self.selection_anchor = self.cursor;
            self.current_index = last;
        }
        // Replacing a multi-selection can be undone, like clearing it by keyboard.
        let count = base_photos.len() + base_folders.len();
        let replaced = base_photos != self.selected_photos || base_folders != self.selected_folders;
        if mode == 0 && count >= 2 && replaced {
            self.cleared_selection_count = count;
            self.cleared_selection_banner_visible = self.show_clear_selection_banner;
        }
        self.record_selection();
    }

    // ── 2D Keyboard Navigation Across Headers & Photo Rows ───────────────────

    /// Moves the cursor to the enclosing folder header without changing the
    /// prime folder. When there is none left, returns the folder above, which the
    /// caller offers in the breadcrumbs instead.
    pub fn cursor_up(&mut self) -> Option<String> {
        self.view_mode = ViewMode::Overview;
        let folder = self.cursor_folder_path();
        let skip = usize::from(!matches!(self.cursor, CursorTarget::Photo(_)));
        let target = Path::new(&folder).ancestors().skip(skip).find_map(|a| {
            self.sections
                .iter()
                .position(|s| Path::new(&s.folder_path) == a)
        });
        match target {
            Some(sec_idx) => {
                self.apply_cursor_with_mode(CursorTarget::Folder(sec_idx), NavMode::Normal, false);
                None
            }
            None => Path::new(&folder)
                .parent()
                .map(|p| p.to_string_lossy().to_string()),
        }
    }

    pub fn move_left_with_mode(&mut self, mode: NavMode) -> bool {
        if self.view_mode == ViewMode::Viewer {
            if self.current_index > 0 {
                let next = (self.current_index - 1) as usize;
                self.apply_cursor_with_mode(CursorTarget::Photo(next), NavMode::Normal, true);
                return true;
            }
            return false;
        }

        let order = self.visible_targets_in_order();
        if order.is_empty() {
            return false;
        }
        let cur_pos = order.iter().position(|t| *t == self.cursor);
        let next_target = match cur_pos {
            Some(pos) if pos > 0 => order[pos - 1],
            None => order[0],
            _ => return false,
        };
        self.apply_cursor_with_mode(next_target, mode, true);
        true
    }

    pub fn move_right_with_mode(&mut self, mode: NavMode) -> bool {
        if self.view_mode == ViewMode::Viewer {
            if self.current_index >= 0 && (self.current_index as usize) + 1 < self.photos.len() {
                let next = (self.current_index + 1) as usize;
                self.apply_cursor_with_mode(CursorTarget::Photo(next), NavMode::Normal, true);
                return true;
            }
            return false;
        }

        let order = self.visible_targets_in_order();
        if order.is_empty() {
            return false;
        }
        let cur_pos = order.iter().position(|t| *t == self.cursor);
        let next_target = match cur_pos {
            Some(pos) if pos + 1 < order.len() => order[pos + 1],
            None => order[0],
            _ => return false,
        };
        self.apply_cursor_with_mode(next_target, mode, true);
        true
    }

    fn current_list_row(&self) -> Option<usize> {
        self.current_list_and_header_rows().map(|(r, _)| r)
    }

    fn target_for_list_row(&self, list_row: usize) -> Option<CursorTarget> {
        match self.rows.get(list_row)? {
            ModelRow::Header { section_index } => Some(CursorTarget::Folder(*section_index)),
            ModelRow::Photos { photo_indices, .. } => {
                if photo_indices.is_empty() {
                    return None;
                }
                let col = self.preferred_col.min(photo_indices.len() - 1);
                Some(CursorTarget::Photo(photo_indices[col]))
            }
        }
    }

    pub fn move_up_with_mode(&mut self, mode: NavMode) -> bool {
        let Some(cur_row) = self.current_list_row() else {
            return false;
        };
        if cur_row == 0 {
            return false;
        }
        let Some(target) = self.target_for_list_row(cur_row - 1) else {
            return false;
        };
        self.apply_cursor_with_mode(target, mode, false);
        true
    }

    pub fn move_down_with_mode(&mut self, mode: NavMode) -> bool {
        let Some(cur_row) = self.current_list_row() else {
            return false;
        };
        if cur_row + 1 >= self.rows.len() {
            return false;
        }
        let Some(target) = self.target_for_list_row(cur_row + 1) else {
            return false;
        };
        self.apply_cursor_with_mode(target, mode, false);
        true
    }

    pub fn jump_rows_with_mode(&mut self, delta: isize, mode: NavMode) -> bool {
        let Some(cur_row) = self.current_list_row() else {
            return false;
        };
        if self.rows.is_empty() {
            return false;
        }
        let max_row = (self.rows.len() as isize) - 1;
        let next_row = ((cur_row as isize) + delta).clamp(0, max_row) as usize;
        if next_row == cur_row {
            return false;
        }
        let Some(target) = self.target_for_list_row(next_row) else {
            return false;
        };
        self.apply_cursor_with_mode(target, mode, false);
        true
    }

    pub fn move_home_with_mode(&mut self, mode: NavMode) -> bool {
        if self.view_mode == ViewMode::Viewer {
            if !self.photos.is_empty() {
                self.apply_cursor_with_mode(CursorTarget::Photo(0), NavMode::Normal, true);
                return true;
            }
            return false;
        }
        let order = self.visible_targets_in_order();
        if let Some(&first) = order.first() {
            self.apply_cursor_with_mode(first, mode, true);
            true
        } else {
            false
        }
    }

    pub fn move_end_with_mode(&mut self, mode: NavMode) -> bool {
        if self.view_mode == ViewMode::Viewer {
            if !self.photos.is_empty() {
                let last = self.photos.len() - 1;
                self.apply_cursor_with_mode(CursorTarget::Photo(last), NavMode::Normal, true);
                return true;
            }
            return false;
        }
        let order = self.visible_targets_in_order();
        if let Some(&last) = order.last() {
            self.apply_cursor_with_mode(last, mode, true);
            true
        } else {
            false
        }
    }

    /// Home and End: the first or last photo of the row the cursor is in. In the
    /// viewer they still mean the first and last photo.
    pub fn move_row_edge_with_mode(&mut self, mode: NavMode, end: bool) -> bool {
        if self.view_mode == ViewMode::Viewer {
            return if end {
                self.move_end_with_mode(mode)
            } else {
                self.move_home_with_mode(mode)
            };
        }
        let CursorTarget::Photo(photo) = self.cursor else {
            return false;
        };
        let Some(pos) = self.photo_positions.get(photo) else {
            return false;
        };
        let Some(ModelRow::Photos { photo_indices, .. }) = self.rows.get(pos.list_row) else {
            return false;
        };
        let target = if end {
            photo_indices.last()
        } else {
            photo_indices.first()
        };
        let Some(&target) = target else {
            return false;
        };
        self.apply_cursor_with_mode(CursorTarget::Photo(target), mode, true);
        true
    }

    pub fn select_photo(&mut self, idx: i32) -> bool {
        self.click_photo(idx, NavMode::Normal)
    }

    pub fn activate_cursor(&mut self) -> bool {
        match self.cursor {
            CursorTarget::Photo(gidx) => {
                self.current_index = gidx as i32;
                if self.view_mode != ViewMode::Viewer {
                    self.view_mode = ViewMode::Viewer;
                    return true;
                }
                false
            }
            CursorTarget::Folder(sec_idx) => {
                if let Some(sec) = self.sections.get(sec_idx) {
                    if !sec.is_root {
                        let target = sec.folder_path.clone();
                        return self.load_directory(&target, true, None, None);
                    } else {
                        let fp = sec.folder_path.clone();
                        return self.toggle_folder_collapsed(&fp);
                    }
                }
                false
            }
            CursorTarget::None => false,
        }
    }

    // ── Clipboard File Paths & Safe Paste Operations ─────────────────────────

    pub fn selected_file_paths(&self) -> Vec<String> {
        // Whatever lies inside a selected folder travels with that folder.
        let inside_selected = |path: &str| {
            Path::new(path).ancestors().skip(1).any(|a| {
                a.to_str()
                    .is_some_and(|a| self.selected_folders.contains(a))
            })
        };
        let mut out = Vec::new();
        let mut photo_indices: Vec<usize> = self.selected_photos.iter().copied().collect();
        photo_indices.sort_unstable();
        for gidx in photo_indices {
            if let Some(p) = self.photos.get(gidx) {
                if !inside_selected(&p.file_path) {
                    out.push(p.file_path.to_string());
                }
            }
        }
        for sec in &self.sections {
            if self.selected_folders.contains(&sec.folder_path)
                && sec.folder_path != AGGREGATE_PATH
                && !inside_selected(&sec.folder_path)
            {
                out.push(sec.folder_path.clone());
            }
        }
        if out.is_empty() {
            match self.cursor {
                CursorTarget::Photo(gidx) => {
                    if let Some(p) = self.photos.get(gidx) {
                        out.push(p.file_path.to_string());
                    }
                }
                CursorTarget::Folder(sec_idx) => {
                    if let Some(sec) = self.sections.get(sec_idx) {
                        if sec.folder_path != AGGREGATE_PATH {
                            out.push(sec.folder_path.clone());
                        }
                    }
                }
                CursorTarget::None => {}
            }
        }
        out
    }

    /// Returns candidate destination folder(s) for Paste:
    /// - If folders are selected -> those selected folders (1 = direct paste, >1 = show popup dialog!).
    /// - Else if selected photos span >1 distinct folders -> those folders (show popup dialog!).
    /// - Else -> the single folder the cursor is currently under!
    pub fn paste_destination_candidates(&self) -> Vec<String> {
        if !self.selected_folders.is_empty() {
            let mut dirs: Vec<String> = self
                .sections
                .iter()
                .filter(|s| self.selected_folders.contains(&s.folder_path))
                .filter(|s| s.folder_path != AGGREGATE_PATH)
                .map(|s| s.folder_path.clone())
                .collect();
            if !dirs.is_empty() {
                dirs.dedup();
                return dirs;
            }
        }
        if self.selected_photos.len() > 1 {
            let mut seen = HashSet::new();
            let mut dirs = Vec::new();
            let mut idxs: Vec<usize> = self.selected_photos.iter().copied().collect();
            idxs.sort_unstable();
            for gidx in idxs {
                if let Some(folder) = self.folder_over(gidx) {
                    if seen.insert(folder.clone()) {
                        dirs.push(folder);
                    }
                }
            }
            if !dirs.is_empty() {
                return dirs;
            }
        }
        let cur = self.cursor_folder_path();
        // An aggregate is not a folder: offer the real ones it was made from.
        if cur == AGGREGATE_PATH {
            let mut dirs: Vec<String> = Vec::new();
            if let Some(spec) = &self.aggregate {
                let parents = spec.photos.iter().filter_map(|p| Path::new(p).parent());
                for dir in spec
                    .folders
                    .iter()
                    .cloned()
                    .chain(parents.map(|p| p.to_string_lossy().to_string()))
                {
                    if !dirs.contains(&dir) {
                        dirs.push(dir);
                    }
                }
            }
            return dirs;
        }
        if !cur.is_empty() {
            vec![cur]
        } else {
            Vec::new()
        }
    }

    // ── Directory Navigation (Alt+Up, Alt+Down, History) ─────────────────────

    /// Alt+Up in the main view: the parent of the prime folder becomes prime.
    pub fn go_up_directory(&mut self) -> bool {
        let Some(parent) = Path::new(&self.root_path)
            .parent()
            .map(|p| p.to_string_lossy().to_string())
        else {
            return false;
        };
        let prev_root = self.root_path.clone();
        self.view_mode = ViewMode::Overview;
        self.load_directory(&parent, true, None, Some(&prev_root))
    }

    pub fn enter_current_photo_subfolder(&mut self) -> bool {
        let target_folder = self.cursor_folder_path();
        if target_folder.is_empty() || target_folder == self.root_path {
            return false;
        }
        let target_file = self.current_photo().map(|p| p.file_path.clone());
        self.view_mode = ViewMode::Overview;
        self.load_directory(&target_folder, true, target_file.as_deref(), None)
    }

    pub fn go_back(&mut self) -> bool {
        self.can_go_back() && self.go_to_history(self.history_pos - 1)
    }

    pub fn go_forward(&mut self) -> bool {
        self.can_go_forward() && self.go_to_history(self.history_pos + 1)
    }

    fn go_to_history(&mut self, pos: isize) -> bool {
        if !Path::new(&self.history[pos as usize].root).is_dir() {
            return false;
        }
        // The snapshot is moved out, not copied; leaving this step saves a new one.
        let entry = &mut self.history[pos as usize];
        let target = Location {
            root: entry.root.clone(),
            aggregate: entry.aggregate.clone(),
            state: entry.state.take(),
        };
        let prev_root = self.root_path.clone();
        self.save_view_state();
        self.history_pos = pos;
        self.view_mode = ViewMode::Overview;
        match target.state {
            Some(state) => self.show_snapshot(target.root, target.aggregate, state),
            None => self.show_folder(target.root, target.aggregate, None, Some(&prev_root)),
        }
        true
    }

    // ── Grid Sizing & Persistent Zoom ────────────────────────────────────────

    pub fn set_viewport_width(&mut self, width: i32) -> bool {
        if width <= 0 {
            return false;
        }
        // Account for left/right padding + right minimap scrollbar width
        let usable = (width - 84).max(1);
        let new_cols = (usable / (self.cell_size + 10)).max(1) as usize;
        if new_cols != self.columns {
            self.columns = new_cols;
            self.rebuild_rows();
            if let CursorTarget::Photo(gidx) = self.cursor {
                if let Some(pos) = self.photo_positions.get(gidx) {
                    if pos.visible {
                        self.preferred_col = pos.col;
                    }
                }
            }
            true
        } else {
            false
        }
    }

    pub fn set_cell_size(&mut self, size: i32, viewport_width: i32) -> bool {
        let clamped = size.clamp(8, 2400); // image size times the view zoom
        if clamped == self.cell_size {
            return false;
        }
        self.cell_size = clamped;
        if viewport_width > 0 {
            let usable = (viewport_width - 84).max(1);
            self.columns = (usable / (self.cell_size + 10)).max(1) as usize;
        }
        self.rebuild_rows();
        if let CursorTarget::Photo(gidx) = self.cursor {
            if let Some(pos) = self.photo_positions.get(gidx) {
                if pos.visible {
                    self.preferred_col = pos.col;
                }
            }
        }
        true
    }

    pub fn reset_zoom_to_fit(&mut self) {
        self.zoom_mode = ZoomMode::Fit;
        self.pan_norm_x = 0.5;
        self.pan_norm_y = 0.5;
    }

    pub fn set_explicit_zoom(&mut self, factor: f64) {
        let mut clamped = factor.clamp(0.05, 128.0);
        const SNAPS: [f64; 15] = [
            0.25, 0.5, 1.0, 2.0, 3.0, 4.0, 6.0, 8.0, 12.0, 16.0, 24.0, 32.0, 48.0, 64.0, 128.0,
        ];
        for snap in SNAPS {
            if ((clamped - snap) / snap).abs() < 0.025 {
                clamped = snap;
                break;
            }
        }
        self.zoom_mode = ZoomMode::Explicit;
        self.zoom_factor = clamped;
    }

    /// Any zoom factor, without snapping: for gestures in progress.
    pub fn set_zoom_raw(&mut self, factor: f64) {
        self.zoom_mode = ZoomMode::Explicit;
        self.zoom_factor = factor.clamp(0.01, 128.0);
    }

    pub fn step_zoom(&mut self, current_effective_scale: f64, multiplier: f64) {
        let base = match self.zoom_mode {
            ZoomMode::Explicit => self.zoom_factor,
            ZoomMode::Fit => current_effective_scale.max(0.05),
        };
        self.set_explicit_zoom(base * multiplier);
    }

    pub fn set_pan_norm(&mut self, nx: f64, ny: f64) -> bool {
        let cx = nx.clamp(0.0, 1.0);
        let cy = ny.clamp(0.0, 1.0);
        if (cx - self.pan_norm_x).abs() > 1e-6 || (cy - self.pan_norm_y).abs() > 1e-6 {
            self.pan_norm_x = cx;
            self.pan_norm_y = cy;
            true
        } else {
            false
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_natural_cmp_orders_numbers_humanly() {
        let mut names = vec![
            "img_10.png",
            "img_2.png",
            "img_1.png",
            "img_02.png",
            "alpha.png",
        ];
        names.sort_by(|a, b| natural_cmp(a, b));
        assert_eq!(
            names,
            vec![
                "alpha.png",
                "img_1.png",
                "img_02.png",
                "img_2.png",
                "img_10.png"
            ]
        );
    }

    /// Typing in the filter over a huge tree: `cargo test --release filter_typing_cost -- --ignored --nocapture`
    #[test]
    #[ignore]
    fn filter_typing_cost() {
        let base = env::temp_dir().join(format!("panopticon_perf_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        for d in 0..3000 {
            let dir = base.join(format!("d{}/e{}", d % 60, d));
            fs::create_dir_all(&dir).unwrap();
            for f in 0..60 {
                fs::write(dir.join(format!("img_{f:03}.jpg")), b"x").unwrap();
            }
        }
        let mut core = AppCore::new(["jpg".to_string()].into_iter().collect());
        core.blocking = true;
        core.init_target(Some(base.to_str().unwrap()));
        println!("photos: {}", core.photos.len());
        for q in [
            "j", "jp", "jpg", "jpgg", "jpggg", "jpgggg", "", "img_01", "img_012",
        ] {
            let t = std::time::Instant::now();
            core.set_search_query(q);
            println!(
                "{q:>8}: {:>6.1} ms, {} photos",
                t.elapsed().as_secs_f64() * 1000.0,
                core.photos.len()
            );
        }
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_flatten_keeps_the_place_and_focus_keeps_the_selection() {
        let base = env::temp_dir().join(format!("panopticon_place_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        for dir in ["a/x", "a/y", "b"] {
            fs::create_dir_all(base.join(dir)).unwrap();
            for f in 0..2 {
                fs::write(base.join(dir).join(format!("img_{f}.jpg")), b"x").unwrap();
            }
        }
        let mut core = AppCore::new(["jpg".to_string()].into_iter().collect());
        core.blocking = true;
        let root = base.to_str().unwrap().to_string();
        core.init_target(Some(&root));
        let a = format!("{root}/a");
        let y = format!("{a}/y");
        let folder_of = |core: &AppCore| match core.cursor {
            CursorTarget::Photo(i) => core.photos[i].folder_path.to_string(),
            _ => String::new(),
        };

        // On the header of a folder the flat view swallows: its first photo, selected
        assert!(core.click_folder(&y, NavMode::Normal));
        assert!(core.toggle_flattened(&root));
        assert_eq!(folder_of(&core), y);
        assert_eq!(core.total_selected_count(), 1);

        // Unflattening leaves the cursor on that photo
        assert!(core.toggle_flattened(&root));
        assert_eq!(folder_of(&core), y);

        // The header of a flattened folder without photos of its own, unflattened
        assert!(core.toggle_flattened(&a));
        assert!(core.click_folder(&a, NavMode::Normal));
        assert!(core.toggle_flattened(&a));
        assert_eq!(folder_of(&core), format!("{a}/x"));

        // Focusing a selected item moves the cursor only
        assert!(core.click_photo(0, NavMode::Normal));
        assert!(core.click_photo(2, NavMode::Shift));
        let selected = core.total_selected_count();
        assert!(core.focus_photo(1));
        assert!(core.cursor == CursorTarget::Photo(1));
        assert_eq!(core.total_selected_count(), selected);
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_rename_keeps_the_focus_and_a_vanished_item_passes_it_on() {
        let base = env::temp_dir().join(format!("panopticon_rename_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("sub")).unwrap();
        for f in ["a.jpg", "b.jpg", "c.jpg", "d.jpg", "sub/e.jpg"] {
            fs::write(base.join(f), b"x").unwrap();
        }
        let mut core = AppCore::new(["jpg".to_string()].into_iter().collect());
        core.blocking = true;
        let root = base.to_str().unwrap().to_string();
        core.init_target(Some(&root));
        let at = |name: &str| format!("{root}/{name}");
        let focused = |core: &AppCore| match core.cursor {
            CursorTarget::Photo(i) => core.photos[i].file_path.to_string(),
            CursorTarget::Folder(s) => core.sections[s].folder_path.clone(),
            CursorTarget::None => String::new(),
        };
        let select = |core: &mut AppCore, name: &str, mode| {
            let i = core.photo_index(&at(name)).unwrap();
            assert!(core.click_photo(i as i32, mode));
        };

        // Gone from disk: the next one takes the focus, the previous at the end
        select(&mut core, "b.jpg", NavMode::Normal);
        fs::remove_file(base.join("b.jpg")).unwrap();
        core.directory_changed(&root, false);
        assert_eq!(focused(&core), at("c.jpg"));

        // Renamed to the far end of the order, reported before the folder is listed again
        select(&mut core, "a.jpg", NavMode::Normal);
        core.rename_asked(false);
        fs::rename(base.join("a.jpg"), base.join("z.jpg")).unwrap();
        core.rename_done(&[at("a.jpg")], &[at("z.jpg")]);
        assert_eq!(focused(&core), at("z.jpg"));
        assert_eq!(core.total_selected_count(), 1);
        assert!(core.take_rename_shown());

        // Listed before it is reported: two selected, the focus on the second
        select(&mut core, "c.jpg", NavMode::Normal);
        select(&mut core, "d.jpg", NavMode::Shift);
        core.rename_asked(false);
        fs::rename(base.join("c.jpg"), base.join("x.jpg")).unwrap();
        fs::rename(base.join("d.jpg"), base.join("y.jpg")).unwrap();
        core.directory_changed(&root, false);
        core.rename_done(&[at("c.jpg"), at("d.jpg")], &[at("x.jpg"), at("y.jpg")]);
        assert_eq!(focused(&core), at("y.jpg"));
        assert_eq!(core.total_selected_count(), 2);

        // A folder: its header keeps the focus, and stays collapsed
        assert!(core.click_folder(&at("sub"), NavMode::Normal));
        core.toggle_folder_collapsed(&at("sub"));
        core.rename_asked(false);
        fs::rename(base.join("sub"), base.join("other")).unwrap();
        core.rename_done(&[at("sub")], &[at("other")]);
        assert_eq!(focused(&core), at("other"));
        assert!(core.collapsed_folders.contains(&at("other")));

        // The folder the focused photo is in, renamed from the folder panel
        core.toggle_folder_collapsed(&at("other"));
        select(&mut core, "other/e.jpg", NavMode::Normal);
        core.rename_asked(true);
        fs::rename(base.join("other"), base.join("third")).unwrap();
        core.rename_done(&[at("other")], &[at("third")]);
        assert_eq!(focused(&core), at("third/e.jpg"));
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_select_all_band_and_parent_folder() {
        let base = env::temp_dir().join(format!("panopticon_band_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("sub")).unwrap();
        for name in ["a.png", "b.png", "c.png", "sub/d.png"] {
            fs::write(base.join(name), b"x").unwrap();
        }
        let mut core = AppCore::new(HashSet::new());
        core.blocking = true;
        core.init_target(Some(base.to_str().unwrap()));

        core.record_selection();
        assert!(core.select_all());
        assert_eq!(
            core.total_selected_count(),
            5,
            "four photos and the subfolder"
        );
        let sub = format!("{}/sub", core.root_path);
        assert_eq!(
            core.selected_file_paths().len(),
            4,
            "d.png travels with sub/"
        );
        core.record_selection();

        // Plain drag replaces, and the previous multi-selection can be restored
        core.begin_band();
        assert!(core.update_band(&[1, 2], &[], 0));
        assert!(!core.update_band(&[1, 2], &[], 0));
        core.end_band(0, 2);
        assert_eq!(core.total_selected_count(), 2);
        assert_eq!(core.cursor, CursorTarget::Photo(2));
        assert!(core.undo_selection());
        assert_eq!(core.total_selected_count(), 5);
        assert!(core.redo_selection());
        assert_eq!(core.total_selected_count(), 2);
        // A change after undo keeps the undone steps reachable
        assert!(core.undo_selection());
        core.click_photo(0, NavMode::Normal);
        core.record_selection();
        assert!(core.undo_selection());
        assert_eq!(core.total_selected_count(), 5);
        assert!(core.undo_selection());
        assert_eq!(core.total_selected_count(), 2);
        assert!(core.undo_selection());
        assert_eq!(core.total_selected_count(), 5);

        // A drag can pick up folders
        core.begin_band();
        core.update_band(&[], &[sub.clone()], 0);
        core.end_band(0, -1);
        assert!(core.is_folder_selected(&sub));

        // Collapse parks the cursor on the header; expanding returns it
        let inside = core
            .photos
            .iter()
            .position(|p| *p.folder_path == *sub)
            .unwrap();
        core.click_photo(inside as i32, NavMode::Normal);
        core.toggle_folder_collapsed(&sub);
        assert!(matches!(core.cursor, CursorTarget::Folder(_)));
        core.toggle_folder_collapsed(&sub);
        assert_eq!(core.cursor, CursorTarget::Photo(inside));
        core.toggle_folder_collapsed(&sub);
        core.click_photo(0, NavMode::Normal);
        core.toggle_folder_collapsed(&sub);
        assert_eq!(core.cursor, CursorTarget::Photo(0), "an explicit move wins");
        core.select_all();

        // Ctrl-drag toggles against the starting selection, Shift-drag adds
        core.begin_band();
        core.update_band(&[0], &[], 2);
        core.end_band(2, 0);
        assert!(!core.is_photo_selected(0));
        core.begin_band();
        core.update_band(&[0], &[], 1);
        core.end_band(1, 0);
        assert_eq!(core.total_selected_count(), 5);

        // Walking up headers, then offers the folder above without entering it
        let root = core.root_path.clone();
        let sub = format!("{root}/sub");
        core.click_folder(&sub, NavMode::Normal);
        assert_eq!(core.cursor_up(), None);
        assert_eq!(core.cursor, CursorTarget::Folder(0));
        let above = Path::new(&root)
            .parent()
            .unwrap()
            .to_string_lossy()
            .to_string();
        assert_eq!(core.cursor_up(), Some(above));
        assert_eq!(core.root_path, root);

        // Shift selection adds to what is already selected
        core.click_photo(0, NavMode::Normal);
        core.click_photo(2, NavMode::Ctrl);
        core.click_photo(3, NavMode::Shift);
        assert!(!core.is_photo_selected(1));
        assert!(
            core.is_folder_selected(&sub),
            "the range crosses the subfolder header"
        );
        assert_eq!(core.total_selected_count(), 4);
        assert!(
            core.is_photo_selected(0) && core.is_photo_selected(2) && core.is_photo_selected(3)
        );

        // Esc unselects and offers to restore; the cursor stays
        let cursor = core.cursor;
        assert!(core.unselect());
        assert!(core.cleared_selection_banner_visible);
        assert_eq!(core.cursor, cursor);
        assert!(!core.unselect());

        // Back returns to the previous prime folder as it was left
        core.click_photo(1, NavMode::Normal);
        core.click_photo(2, NavMode::Ctrl);
        core.toggle_folder_collapsed(&sub);
        core.view_scroll = 42.0;
        assert!(core.load_directory(&sub, true, None, None));
        assert_eq!(
            core.tree_rows[0].path, sub,
            "tree top follows the prime folder"
        );
        core.toggle_folder_collapsed(&sub);
        assert!(core.go_back());
        assert_eq!(core.root_path, root);
        assert!(core.is_photo_selected(1) && core.is_photo_selected(2));
        assert_eq!(core.total_selected_count(), 2);
        assert!(core.is_folder_collapsed(&sub));
        assert_eq!(core.take_restore_scroll(), Some(42.0));

        // Pinning "/" as the tree top keeps the prime folder
        core.set_tree_top_is_fs_root(true);
        assert_eq!(core.tree_rows[0].path, "/");
        assert_eq!(core.tree_current_path(), Some(root.as_str()));

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_async_flatten_nested_collapse_and_aggregate() {
        let base = env::temp_dir().join(format!("panopticon_async_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("a/deep")).unwrap();
        fs::create_dir_all(base.join("b")).unwrap();
        for name in [
            "top.png",
            "a/a1.png",
            "a/deep/d1.png",
            "a/deep/d2.png",
            "b/b1.png",
        ] {
            fs::write(base.join(name), b"x").unwrap();
        }
        let wait = |core: &mut AppCore| {
            for _ in 0..500 {
                core.take_results();
                if !core.is_loading() {
                    return;
                }
                std::thread::sleep(std::time::Duration::from_millis(5));
            }
            panic!("listing did not finish");
        };

        // Opening returns at once; contents arrive through poll()
        let mut core = AppCore::new(HashSet::new());
        core.init_target(Some(base.to_str().unwrap()));
        assert!(core.is_loading() && core.photos.is_empty());
        assert!(core.sections[0].is_loading);
        wait(&mut core);
        assert_eq!(core.photos.len(), 5);
        assert_eq!(core.cursor, CursorTarget::Photo(0));
        assert_eq!(core.total_selected_count(), 1);

        let root = core.root_path.clone();
        let a = format!("{root}/a");
        let deep = format!("{a}/deep");

        // Collapsing a parent hides its subfolders, and the cursor comes back
        let inner = core.photo_index(&format!("{deep}/d2.png")).unwrap();
        core.click_photo(inner as i32, NavMode::Normal);
        let rows = core.rows.len();
        core.toggle_folder_collapsed(&a);
        assert!(core.rows.len() < rows - 2);
        assert!(!core.photo_positions[inner].visible);
        assert_eq!(core.focused_folder_path(), Some(a.as_str()));
        core.toggle_folder_collapsed(&a);
        assert_eq!(core.cursor, CursorTarget::Photo(inner));

        // Flattening gathers the subfolders; pasting under it targets it
        assert!(core.toggle_flattened(&a));
        assert!(!core.sections.iter().any(|s| s.folder_path == deep));
        let sec = core.sections.iter().find(|s| s.folder_path == a).unwrap();
        assert_eq!(sec.photo_indices.len(), 3);
        let inner = core.photo_index(&format!("{deep}/d2.png")).unwrap();
        assert_eq!(
            core.cursor,
            CursorTarget::Photo(inner),
            "the cursor stays on its file"
        );
        assert_eq!(core.paste_destination_candidates(), vec![a.clone()]);
        core.toggle_flattened(&a);
        assert_eq!(core.paste_destination_candidates(), vec![deep.clone()]);

        // Aggregate a folder and a picked image, with and without subfolders
        let b1 = core.photo_index(&format!("{root}/b/b1.png")).unwrap();
        core.click_folder(&a, NavMode::Normal);
        core.click_photo(b1 as i32, NavMode::Ctrl);
        assert!(core.aggregate_selection(true));
        wait(&mut core);
        assert_eq!(core.sections.len(), 1);
        assert_eq!(core.photos.len(), 4);
        assert!(core.go_back());
        wait(&mut core);
        assert_eq!(
            core.total_selected_count(),
            2,
            "Back restores the selection"
        );
        assert!(core.aggregate_selection(false));
        wait(&mut core);
        assert_eq!(core.photos.len(), 2);

        // Both are kept, newest first; one can be renamed and opened again from the list
        assert_eq!(core.aggregate_book.items.len(), 2);
        let newest = core.current_aggregate_id().unwrap();
        assert_eq!(core.aggregate_book.items[0].id, newest);
        let older = core.aggregate_book.items[1].id;
        assert!(core.aggregate_book.rename(older, "Mixed"));
        assert!(core.go_back());
        wait(&mut core);
        assert!(
            core.current_aggregate_id().is_none() || core.current_aggregate_id() != Some(newest)
        );
        assert!(core.open_aggregate(older));
        wait(&mut core);
        assert_eq!(core.photos.len(), 4);
        assert_eq!(core.current_aggregate_id(), Some(older));

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_watching_snapshot_history_and_deletable_paths() {
        let base = env::temp_dir().join(format!("panopticon_watch_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("sub")).unwrap();
        fs::write(base.join("a.png"), b"x").unwrap();
        fs::write(base.join("sub/b.png"), b"x").unwrap();
        let mut core = AppCore::new(HashSet::new());
        core.blocking = true;
        core.init_target(Some(base.to_str().unwrap()));
        let root = core.root_path.clone();
        let sub = format!("{root}/sub");

        assert!(core.take_unwatched(100).contains(&root));
        assert!(core.take_unwatched(100).is_empty());

        // A new file shows up once the watcher reports its folder
        fs::write(base.join("c.png"), b"x").unwrap();
        core.directory_changed(&root, false);
        assert_eq!(core.photos.len(), 3);
        let c = format!("{root}/c.png");
        assert!(core.file_changed(&c));
        assert!(core.photos[core.photo_index(&c).unwrap()]
            .thumb_url
            .ends_with("?v=1"));

        // Back shows the snapshot, and notices what changed meanwhile
        assert!(core.load_directory(&sub, true, None, None));
        fs::write(base.join("d.png"), b"x").unwrap();
        core.directory_changed(&root, false);
        assert!(core.go_back());
        assert_eq!(core.photos.len(), 4);

        // Nothing selected, nothing to delete; the prime folder is never offered
        core.unselect();
        assert!(core.deletable_paths().is_empty());
        core.click_folder(&root, NavMode::Normal);
        assert!(core.deletable_paths().is_empty());
        assert!(core.invert_selection());
        assert!(!core.deletable_paths().is_empty());

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_filter_words_and_the_focus_surviving_a_prime_folder_change() {
        let base = env::temp_dir().join(format!("panopticon_focus_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("sub")).unwrap();
        fs::create_dir_all(base.join("other")).unwrap();
        for f in [
            "a.png",
            "sub/holiday_01.png",
            "sub/holiday_02.png",
            "other/holiday_03.png",
        ] {
            fs::write(base.join(f), b"x").unwrap();
        }
        let mut core = AppCore::new(HashSet::new());
        core.blocking = true;
        core.init_target(Some(base.join("sub").to_str().unwrap()));
        let wait = |core: &mut AppCore| {
            for _ in 0..200 {
                core.take_results();
                if !core.is_loading() {
                    break;
                }
                std::thread::sleep(std::time::Duration::from_millis(5));
            }
        };
        wait(&mut core);

        // Focus the second photo, go up: the same photo keeps the focus
        let wanted = format!("{}/holiday_02.png", core.root_path);
        let i = core.photo_index(&wanted).unwrap();
        core.click_photo(i as i32, NavMode::Normal);
        assert!(core.go_up_directory());
        wait(&mut core);
        let at = core.current_photo().map(|p| p.file_path.to_string());
        assert_eq!(at.as_deref(), Some(wanted.as_str()));

        // A filter is read against the path below the prime folder
        core.set_search_query("other/holiday_03");
        wait(&mut core);
        assert_eq!(core.photos.len(), 1);
        core.set_search_query("sub.*02"); // a regular expression, by default
        wait(&mut core);
        assert_eq!(core.photos.len(), 1);
        core.set_search_mode(FilterMode::Fixed);
        wait(&mut core);
        assert_eq!(core.photos.len(), 0); // `.*` is only text now
        core.set_search_mode(FilterMode::Glob);
        core.set_search_query("*_0[12].png");
        wait(&mut core);
        assert_eq!(core.photos.len(), 2);
        core.set_search_mode(FilterMode::Regex);
        core.set_search_query("(");
        wait(&mut core);
        assert!(!core.search_error().is_empty());
        assert_eq!(core.photos.len(), 4); // a pattern that does not parse hides nothing
        core.set_search_query("");
        wait(&mut core);

        // The filter stays when the prime folder changes
        core.set_search_query("holiday");
        wait(&mut core);
        let wanted = core.root_path.clone();
        assert!(core.load_directory(&format!("{wanted}/sub"), true, None, None));
        wait(&mut core);
        assert_eq!(core.search_query, "holiday");
        assert_eq!(core.photos.len(), 2);
        assert!(core.go_back()); // the snapshot is shown with the filter now in force
        wait(&mut core);
        assert_eq!(core.search_query, "holiday");
        assert_eq!(core.photos.len(), 3);
        core.set_search_query("");
        wait(&mut core);

        // Chips follow the filter too: a subfolder stays while its name matches
        let root = core.root_path.clone();
        let chips = |core: &AppCore| -> Vec<String> {
            core.sections
                .iter()
                .find(|s| s.folder_path == root)
                .map(|s| s.child_dirs.iter().map(|c| c.name.to_string()).collect())
                .unwrap_or_default()
        };
        let mut all = chips(&core);
        all.sort();
        assert_eq!(all, ["other", "sub"]);
        core.set_search_query("png"); // matches the images, not the subfolders' names
        wait(&mut core);
        assert!(chips(&core)
            .iter()
            .all(|c| ["sub", "other"].contains(&c.as_str())));
        core.set_search_query("oth");
        wait(&mut core);
        assert!(!chips(&core).contains(&"sub".to_string()));
        core.set_search_query("");

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_selection_collapse_tree_and_paste() {
        let base = env::temp_dir().join(format!("panopticon_v2_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let root = base.join("gallery");
        fs::create_dir_all(root.join("sub_a/nested")).unwrap();
        fs::create_dir_all(root.join("sub_b")).unwrap();

        fs::write(base.join("parent.png"), b"parent").unwrap();
        for i in 1..=5 {
            fs::write(root.join(format!("r_{i}.png")), format!("r{i}")).unwrap();
        }
        fs::write(root.join("sub_a/a_1.png"), b"a1").unwrap();
        fs::write(root.join("sub_a/a_2.png"), b"a2").unwrap();
        fs::write(root.join("sub_a/nested/n_2.png"), b"n2").unwrap();
        fs::write(root.join("sub_a/nested/n_10.png"), b"n10").unwrap();
        fs::write(root.join("sub_b/b_1.png"), b"b1").unwrap();

        let mut core = AppCore::new(HashSet::new());
        core.blocking = true;
        core.columns = 4;
        core.init_target(Some(root.to_str().unwrap()));

        // Initial selection is Photo(0)
        assert_eq!(core.cursor, CursorTarget::Photo(0));
        assert_eq!(core.total_selected_count(), 1);

        // Shift+Right builds multi-selection [0, 1, 2]
        assert!(core.move_right_with_mode(NavMode::Shift));
        assert!(core.move_right_with_mode(NavMode::Shift));
        assert_eq!(core.total_selected_count(), 3);
        assert!(core.is_photo_selected(0));
        assert!(core.is_photo_selected(1));
        assert!(core.is_photo_selected(2));

        // Ctrl+Right moves cursor to 3 WITHOUT altering multi-selection
        assert!(core.move_right_with_mode(NavMode::Ctrl));
        assert_eq!(core.cursor, CursorTarget::Photo(3));
        assert_eq!(core.total_selected_count(), 3);
        assert!(!core.is_photo_selected(3));

        // Ctrl+Space adds photo 3 to selection -> 4 selected
        assert!(core.toggle_cursor_selection());
        assert_eq!(core.total_selected_count(), 4);
        assert!(core.is_photo_selected(3));
        core.record_selection();

        // Plain Arrow Left clears multi-selection and triggers undo banner!
        assert!(core.move_left_with_mode(NavMode::Normal));
        assert_eq!(core.total_selected_count(), 1);
        assert!(core.cleared_selection_banner_visible);
        assert_eq!(core.cleared_selection_count, 4);

        // Restore cleared selection brings back all 4 items!
        assert!(core.undo_selection());
        assert_eq!(core.total_selected_count(), 4);
        assert!(!core.cleared_selection_banner_visible);

        // Collapse current folder (root) with Alt+' -> cursor moves to Folder(0), photos hidden from rows
        assert!(core.toggle_collapse_selected_or_current());
        assert!(core.is_folder_collapsed(&core.root_path));
        assert_eq!(core.cursor, CursorTarget::Folder(0));
        // Expand again
        assert!(core.toggle_collapse_selected_or_current());
        assert!(!core.is_folder_collapsed(&core.root_path));

        // The tree starts at the prime folder; entering below it only scrolls
        let root_s = core.root_path.clone();
        let sub_a = format!("{root_s}/sub_a");
        assert_eq!(core.tree_rows[0].path, root_s);
        let sub_a_row = core.tree_rows.iter().position(|r| r.path == sub_a).unwrap() as i32;
        assert!(matches!(
            core.tree_activate_row(sub_a_row),
            Activation::Scrolled(_)
        ));
        assert_eq!(core.root_path, root_s);
        assert_eq!(core.tree_current_path(), Some(sub_a.as_str()));

        // Alt+Up / Alt+Down move the tree's top without touching the prime folder
        let above = base.canonicalize().unwrap().to_string_lossy().to_string();
        assert!(core.tree_raise_top());
        assert_eq!(core.tree_rows[0].path, above);
        assert_eq!(core.root_path, root_s);
        assert_eq!(core.tree_current_path(), Some(sub_a.as_str()));
        assert!(core.tree_lower_top());
        assert_eq!(core.tree_rows[0].path, root_s);
        assert!(!core.tree_lower_top());

        // With "/" pinned, entering a folder outside the prime folder makes it prime
        core.set_tree_top_is_fs_root(true);
        let parent = base.canonicalize().unwrap().to_string_lossy().to_string();
        let row = core
            .tree_rows
            .iter()
            .position(|r| r.path == parent)
            .unwrap() as i32;
        assert_eq!(core.tree_click_row(row), Activation::Nothing);
        assert_eq!(core.root_path, root_s);
        assert_eq!(core.tree_activate_row(row), Activation::Entered);
        assert_eq!(core.root_path, parent);

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn test_expand_selected_only_ever_expands() {
        let base = env::temp_dir().join(format!("panopticon_expand_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        for dir in ["a/inner", "b", "c"] {
            fs::create_dir_all(base.join(dir)).unwrap();
            fs::write(base.join(dir).join("x.png"), b"x").unwrap();
        }
        let mut core = AppCore::new(HashSet::new());
        core.init_target(Some(base.to_str().unwrap()));
        for _ in 0..500 {
            core.take_results();
            if !core.is_loading() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        let root = core.root_path.clone();
        let [a, inner, b, c] = ["a", "a/inner", "b", "c"].map(|d| format!("{root}/{d}"));
        for folder in [&inner, &a, &b, &c] {
            core.toggle_folder_collapsed(folder);
        }
        // Two collapsed and one open folder selected: both open, nothing closes
        core.click_folder(&a, NavMode::Normal);
        core.toggle_folder_collapsed(&c);
        core.click_folder(&b, NavMode::Ctrl);
        core.click_folder(&c, NavMode::Ctrl);
        assert!(core.expand_selected_or_current());
        assert!(!core.collapsed_folders.contains(&a));
        assert!(!core.collapsed_folders.contains(&b));
        assert!(!core.collapsed_folders.contains(&c));
        assert!(
            core.collapsed_folders.contains(&inner),
            "one that was not selected stays as it was"
        );
        assert!(!core.expand_selected_or_current(), "nothing left to open");
        assert!(core.collapsed_folders.contains(&inner));
        // With nothing selected it is the folder under the cursor
        core.click_folder(&inner, NavMode::Normal);
        core.unselect();
        assert!(core.selected_folders.is_empty());
        assert!(core.expand_selected_or_current());
        assert!(core.collapsed_folders.is_empty());
        let _ = fs::remove_dir_all(&base);
    }
}
