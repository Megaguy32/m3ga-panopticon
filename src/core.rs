//! Pure Rust core for recursive `ls -R` folder scanning, collapsible/selectable folders,
//! Gwenview-style multi-selection with undoable clear banner, expandable file tree,
//! safe clipboard file copy/move operations, 2D keyboard navigation, and persistent zoom.

use std::cmp::Ordering;
use std::collections::HashSet;
use std::env;
use std::fs;
use std::os::unix::fs::MetadataExt;
use std::path::{Component, Path, PathBuf};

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

pub fn format_bytes(bytes: u64) -> String {
    const UNITS: [&str; 4] = ["B", "KB", "MB", "GB"];
    let mut val = bytes as f64;
    for (idx, unit) in UNITS.iter().enumerate() {
        if val < 1024.0 || idx == UNITS.len() - 1 {
            if idx == 0 {
                return format!("{bytes} B");
            }
            return format!("{val:.1} {unit}");
        }
        val /= 1024.0;
    }
    format!("{val:.1} GB")
}

#[derive(Clone, Debug)]
pub struct ChildDirItem {
    pub name: String,
    pub path: String,
}

#[derive(Clone, Debug)]
pub struct PhotoEntry {
    pub global_index: usize,
    pub file_name: String,
    pub file_path: String,
    pub folder_path: String,
    pub rel_folder: String,
    pub file_size: u64,
    pub thumb_url: String,
    pub full_url: String,
}

#[derive(Clone, Debug)]
pub struct FolderSection {
    pub heading: String,
    pub folder_path: String,
    pub folder_name: String,
    pub is_root: bool,
    pub photo_indices: Vec<usize>,
    pub child_dirs: Vec<ChildDirItem>,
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
    pub in_main_pane: bool,
}

type ScannedSection = (String, String, bool, Vec<PhotoEntry>, Vec<ChildDirItem>);

pub struct AppCore {
    supported_exts: HashSet<String>,
    pub root_path: String,
    pub recursive: bool,
    pub show_empty_folders: bool,
    pub show_hidden: bool,
    pub search_query: String,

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
    pub last_cleared_photos: HashSet<usize>,
    pub last_cleared_folders: HashSet<String>,
    pub show_clear_selection_banner: bool,

    // Expandable Left File Tree
    pub tree_rows: Vec<TreeRow>,
    pub tree_expanded: HashSet<String>,
    pub tree_current_index: i32,

    // Directory history (Alt+Left / Alt+Right)
    history: Vec<String>,
    history_pos: isize,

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
            root_path: String::new(),
            recursive: true,
            show_empty_folders: false,
            show_hidden: false,
            search_query: String::new(),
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
            last_cleared_photos: HashSet::new(),
            last_cleared_folders: HashSet::new(),
            show_clear_selection_banner: true,
            tree_rows: Vec::new(),
            tree_expanded: HashSet::new(),
            tree_current_index: 0,
            history: Vec::new(),
            history_pos: -1,
            zoom_mode: ZoomMode::Fit,
            zoom_factor: 1.0,
            pan_norm_x: 0.5,
            pan_norm_y: 0.5,
            show_pixel_grid: false,
        }
    }

    pub fn init_target(&mut self, initial_target: Option<&str>) {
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
                        self.load_directory(&parent_s, true, Some(&file_s), None);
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

    /// Folder path that the cursor is currently inside (either focused header, focused photo's folder, or root).
    pub fn cursor_folder_path(&self) -> String {
        match self.cursor {
            CursorTarget::Folder(sec_idx) => self
                .sections
                .get(sec_idx)
                .map(|s| s.folder_path.clone())
                .unwrap_or_else(|| self.root_path.clone()),
            CursorTarget::Photo(gidx) => self
                .photos
                .get(gidx)
                .map(|p| p.folder_path.clone())
                .unwrap_or_else(|| self.root_path.clone()),
            CursorTarget::None => self.root_path.clone(),
        }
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

        if push_history {
            let should_push = self.history_pos < 0
                || self.history.get(self.history_pos as usize) != Some(&norm_root);
            if should_push {
                let keep_len = (self.history_pos + 1).max(0) as usize;
                self.history.truncate(keep_len);
                self.history.push(norm_root.clone());
                self.history_pos = (self.history.len() as isize) - 1;
            }
        }

        self.root_path = norm_root.clone();
        self.search_query.clear();
        self.tree_expanded.insert(norm_root);
        self.cleared_selection_banner_visible = false;
        self.rescan_current_root(select_file, prefer_subpath);
        true
    }

    pub fn rescan_current_root(
        &mut self,
        select_file: Option<&str>,
        prefer_subpath: Option<&str>,
    ) {
        let norm_root = self.root_path.clone();
        if norm_root.is_empty() {
            return;
        }

        let mut raw_sections: Vec<ScannedSection> = Vec::new();
        let mut visited_inodes: HashSet<(u64, u64)> = HashSet::new();

        self.scan_dir_recursive(
            Path::new(&norm_root),
            ".",
            true,
            &mut visited_inodes,
            &mut raw_sections,
        );

        self.rebuild_filtered_model_from_raw(raw_sections, select_file, prefer_subpath);
        self.rebuild_file_tree();
    }

    fn scan_dir_recursive(
        &self,
        dir: &Path,
        rel_path: &str,
        is_root: bool,
        visited: &mut HashSet<(u64, u64)>,
        out_sections: &mut Vec<ScannedSection>,
    ) {
        if let Ok(meta) = fs::metadata(dir) {
            let key = (meta.dev(), meta.ino());
            if !visited.insert(key) {
                return;
            }
        }

        let read_dir = match fs::read_dir(dir) {
            Ok(rd) => rd,
            Err(_) => return,
        };

        let mut photo_files: Vec<(String, PathBuf, u64)> = Vec::new();
        let mut subdirs: Vec<(String, PathBuf)> = Vec::new();

        for entry_res in read_dir {
            let entry = match entry_res {
                Ok(e) => e,
                Err(_) => continue,
            };
            let name = entry.file_name().to_string_lossy().to_string();
            if !self.show_hidden && name.starts_with('.') {
                continue;
            }
            let path = entry.path();
            let sym_meta = match fs::symlink_metadata(&path) {
                Ok(m) => m,
                Err(_) => continue,
            };
            if sym_meta.is_dir() {
                subdirs.push((name, path));
            } else if let Ok(meta) = fs::metadata(&path) {
                if meta.is_file() {
                    let ext_ok = path
                        .extension()
                        .and_then(|e| e.to_str())
                        .map(|e| self.supported_exts.contains(&e.to_ascii_lowercase()))
                        .unwrap_or(false);
                    if ext_ok {
                        photo_files.push((name, path, meta.len()));
                    }
                }
            }
        }

        photo_files.sort_by(|a, b| natural_cmp(&a.0, &b.0));
        subdirs.sort_by(|a, b| natural_cmp(&a.0, &b.0));

        let dir_str = dir.to_string_lossy().to_string();
        let mut section_photos = Vec::with_capacity(photo_files.len());
        for (fname, fpath, fsize) in photo_files {
            let fpath_str = fpath.to_string_lossy().to_string();
            let encoded = percent_encode_path(&fpath_str);
            section_photos.push(PhotoEntry {
                global_index: 0,
                file_name: fname,
                file_path: fpath_str,
                folder_path: dir_str.clone(),
                rel_folder: rel_path.to_string(),
                file_size: fsize,
                thumb_url: format!("image://thumb/{encoded}"),
                full_url: format!("image://full/{encoded}"),
            });
        }

        let child_dirs: Vec<ChildDirItem> = subdirs
            .iter()
            .map(|(n, p)| ChildDirItem {
                name: n.clone(),
                path: p.to_string_lossy().to_string(),
            })
            .collect();

        out_sections.push((
            rel_path.to_string(),
            dir_str,
            is_root,
            section_photos,
            child_dirs,
        ));

        if self.recursive {
            for (sub_name, sub_path) in subdirs {
                let child_rel = if rel_path == "." {
                    format!("./{sub_name}")
                } else {
                    format!("{rel_path}/{sub_name}")
                };
                self.scan_dir_recursive(&sub_path, &child_rel, false, visited, out_sections);
            }
        }
    }

    fn rebuild_filtered_model_from_raw(
        &mut self,
        raw_sections: Vec<ScannedSection>,
        select_file: Option<&str>,
        prefer_subpath: Option<&str>,
    ) {
        self.sections.clear();
        self.photos.clear();
        self.selected_photos.clear();
        self.selected_folders.clear();

        let query = self.search_query.trim().to_lowercase();
        let mut root_fallback_children: Vec<ChildDirItem> = Vec::new();

        for (rel_path, folder_path, is_root, sec_photos, child_dirs) in raw_sections {
            if is_root {
                root_fallback_children = child_dirs.clone();
            }

            let mut kept_indices = Vec::new();
            for mut p in sec_photos {
                if !query.is_empty() {
                    let hay_name = p.file_name.to_lowercase();
                    let hay_rel = p.rel_folder.to_lowercase();
                    if !hay_name.contains(&query) && !hay_rel.contains(&query) {
                        continue;
                    }
                }
                let gidx = self.photos.len();
                p.global_index = gidx;
                self.photos.push(p);
                kept_indices.push(gidx);
            }

            let include = !kept_indices.is_empty()
                || (self.show_empty_folders && query.is_empty())
                || (!self.recursive && is_root);

            if include {
                let folder_name = Path::new(&folder_path)
                    .file_name()
                    .map(|s| s.to_string_lossy().to_string())
                    .unwrap_or_else(|| "/".to_string());
                self.sections.push(FolderSection {
                    heading: format!("{rel_path}:"),
                    folder_path,
                    folder_name,
                    is_root,
                    photo_indices: kept_indices,
                    child_dirs,
                });
            }
        }

        if self.sections.is_empty() {
            let folder_name = self.root_name();
            self.sections.push(FolderSection {
                heading: ".:".to_string(),
                folder_path: self.root_path.clone(),
                folder_name,
                is_root: true,
                photo_indices: Vec::new(),
                child_dirs: root_fallback_children,
            });
        }

        self.rebuild_rows();

        let mut target_idx: i32 = if self.photos.is_empty() { -1 } else { 0 };
        if let Some(sel) = select_file {
            if let Some(found) = self.photos.iter().find(|p| p.file_path == sel) {
                target_idx = found.global_index as i32;
            }
        } else if let Some(sub) = prefer_subpath {
            let prefix = format!("{}/", sub.trim_end_matches('/'));
            if let Some(found) = self
                .photos
                .iter()
                .find(|p| p.folder_path == sub || p.folder_path.starts_with(&prefix))
            {
                target_idx = found.global_index as i32;
            }
        }

        if target_idx >= 0 {
            let gidx = target_idx as usize;
            self.cursor = CursorTarget::Photo(gidx);
            self.current_index = target_idx;
            self.selected_photos.insert(gidx);
            self.selection_anchor = CursorTarget::Photo(gidx);
            if let Some(pos) = self.photo_positions.get(gidx) {
                self.preferred_col = pos.col;
            }
        } else if !self.sections.is_empty() {
            self.cursor = CursorTarget::Folder(0);
            self.current_index = -1;
            self.selected_folders
                .insert(self.sections[0].folder_path.clone());
            self.selection_anchor = CursorTarget::Folder(0);
        } else {
            self.cursor = CursorTarget::None;
            self.current_index = -1;
            self.selection_anchor = CursorTarget::None;
        }
    }

    pub fn set_search_query(&mut self, query: &str) {
        let trimmed = query.to_string();
        if trimmed == self.search_query {
            return;
        }
        let prev_file = self.current_photo().map(|p| p.file_path.clone());
        self.search_query = trimmed;
        self.rescan_current_root(prev_file.as_deref(), None);
    }

    pub fn rebuild_rows(&mut self) {
        let cols = self.columns.max(1);
        self.rows.clear();
        self.section_header_rows.clear();
        self.photo_positions.clear();
        self.photo_positions
            .resize(self.photos.len(), PhotoGridPos::default());

        for (sec_idx, sec) in self.sections.iter().enumerate() {
            let header_row = self.rows.len();
            self.section_header_rows.push(header_row);
            self.rows.push(ModelRow::Header {
                section_index: sec_idx,
            });

            if self.collapsed_folders.contains(&sec.folder_path) {
                continue;
            }

            for chunk in sec.photo_indices.chunks(cols) {
                let list_row = self.rows.len();
                let vec_chunk = chunk.to_vec();
                for (col_idx, &gidx) in vec_chunk.iter().enumerate() {
                    self.photo_positions[gidx] = PhotoGridPos {
                        list_row,
                        header_row,
                        col: col_idx,
                        visible: true,
                    };
                }
                self.rows.push(ModelRow::Photos {
                    section_index: sec_idx,
                    photo_indices: vec_chunk,
                });
            }
        }
    }

    // ── Expandable Left File Tree ────────────────────────────────────────────

    pub fn rebuild_file_tree(&mut self) {
        let prev_path = self
            .tree_rows
            .get(self.tree_current_index.max(0) as usize)
            .map(|r| r.path.clone());

        self.tree_rows.clear();
        if self.root_path.is_empty() {
            self.tree_current_index = -1;
            return;
        }

        let visible_sections: HashSet<String> = self
            .sections
            .iter()
            .map(|s| s.folder_path.clone())
            .collect();

        let root_path = self.root_path.clone();
        self.tree_expanded.insert(root_path.clone());

        let mut visited: HashSet<(u64, u64)> = HashSet::new();
        self.build_tree_recursive(
            Path::new(&root_path),
            ".",
            0,
            &visible_sections,
            &mut visited,
        );

        if let Some(pp) = prev_path {
            if let Some(pos) = self.tree_rows.iter().position(|r| r.path == pp) {
                self.tree_current_index = pos as i32;
                return;
            }
        }
        self.tree_current_index = if self.tree_rows.is_empty() { -1 } else { 0 };
    }

    fn build_tree_recursive(
        &mut self,
        dir: &Path,
        rel_path: &str,
        depth: i32,
        visible_sections: &HashSet<String>,
        visited: &mut HashSet<(u64, u64)>,
    ) {
        if let Ok(meta) = fs::metadata(dir) {
            if !visited.insert((meta.dev(), meta.ino())) {
                return;
            }
        }

        let mut subdirs: Vec<(String, PathBuf)> = Vec::new();
        let mut direct_photos = 0i32;

        if let Ok(rd) = fs::read_dir(dir) {
            for entry in rd.flatten() {
                let name = entry.file_name().to_string_lossy().to_string();
                if !self.show_hidden && name.starts_with('.') {
                    continue;
                }
                let p = entry.path();
                if let Ok(sm) = fs::symlink_metadata(&p) {
                    if sm.is_dir() {
                        subdirs.push((name, p));
                    } else if let Ok(m) = fs::metadata(&p) {
                        if m.is_file() {
                            let is_img = p
                                .extension()
                                .and_then(|e| e.to_str())
                                .map(|e| self.supported_exts.contains(&e.to_ascii_lowercase()))
                                .unwrap_or(false);
                            if is_img {
                                direct_photos += 1;
                            }
                        }
                    }
                }
            }
        }
        subdirs.sort_by(|a, b| natural_cmp(&a.0, &b.0));

        let dir_str = dir.to_string_lossy().to_string();
        let name = if depth == 0 {
            self.root_name()
        } else {
            dir.file_name()
                .map(|s| s.to_string_lossy().to_string())
                .unwrap_or_else(|| dir_str.clone())
        };
        let has_children = !subdirs.is_empty();
        let is_expanded = has_children && self.tree_expanded.contains(&dir_str);
        let in_main_pane = visible_sections.contains(dir_str.as_str());

        self.tree_rows.push(TreeRow {
            name,
            path: dir_str.clone(),
            rel_path: rel_path.to_string(),
            depth,
            has_children,
            is_expanded,
            direct_photo_count: direct_photos,
            in_main_pane,
        });

        if is_expanded {
            for (sub_name, sub_path) in subdirs {
                let child_rel = if rel_path == "." {
                    format!("./{sub_name}")
                } else {
                    format!("{rel_path}/{sub_name}")
                };
                self.build_tree_recursive(
                    &sub_path,
                    &child_rel,
                    depth + 1,
                    visible_sections,
                    visited,
                );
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
        self.tree_current_index = row;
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

    /// Activates the tree row (Enter / click / double-click):
    /// - If the folder is currently visible as a section in the main overview, focuses & scrolls to it (returns Some(header_row)).
    /// - Otherwise opens that folder as the new root directory in the main pane (returns None after loading it).
    pub fn tree_activate_row(&mut self, row: i32) -> (bool, Option<usize>) {
        let Some(tr) = self.tree_rows.get(row.max(0) as usize).cloned() else {
            return (false, None);
        };
        self.tree_current_index = row;

        if let Some(sec_idx) = self
            .sections
            .iter()
            .position(|s| s.folder_path == tr.path)
        {
            self.view_mode = ViewMode::Overview;
            self.apply_cursor_with_mode(CursorTarget::Folder(sec_idx), NavMode::Normal, false);
            let hrow = self.section_header_rows.get(sec_idx).copied().unwrap_or(0);
            return (true, Some(hrow));
        }

        // Folder is not visible in the main pane -> open it as the new root directory!
        self.view_mode = ViewMode::Overview;
        let loaded = self.load_directory(&tr.path, true, None, None);
        (loaded, None)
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
                        .position(|s| &s.folder_path == folder_path)?;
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
            self.last_cleared_photos = self.selected_photos.clone();
            self.last_cleared_folders = self.selected_folders.clone();
            self.cleared_selection_count = prev_count;
            if self.show_clear_selection_banner {
                self.cleared_selection_banner_visible = true;
            }
        }
        self.selected_photos.clear();
        self.selected_folders.clear();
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
        match mode {
            NavMode::Normal => {
                self.clear_selection_with_banner();
                self.cursor = new_target;
                self.select_target(new_target);
                self.selection_anchor = new_target;
            }
            NavMode::Ctrl => {
                // Move cursor WITHOUT altering selection!
                self.cursor = new_target;
            }
            NavMode::Shift => {
                self.cleared_selection_banner_visible = false;
                let anchor = if self.selection_anchor == CursorTarget::None {
                    self.cursor
                } else {
                    self.selection_anchor
                };
                self.selection_anchor = anchor;
                self.cursor = new_target;

                let order = self.visible_targets_in_order();
                let pos_a = order.iter().position(|t| *t == anchor);
                let pos_b = order.iter().position(|t| *t == new_target);
                if let (Some(a), Some(b)) = (pos_a, pos_b) {
                    let (lo, hi) = if a <= b { (a, b) } else { (b, a) };
                    self.selected_photos.clear();
                    self.selected_folders.clear();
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

    pub fn restore_cleared_selection(&mut self) -> bool {
        if self.last_cleared_photos.is_empty() && self.last_cleared_folders.is_empty() {
            return false;
        }
        let valid_folders: HashSet<String> = self
            .sections
            .iter()
            .map(|s| s.folder_path.clone())
            .collect();
        self.selected_photos = self
            .last_cleared_photos
            .iter()
            .copied()
            .filter(|&idx| idx < self.photos.len())
            .collect();
        self.selected_folders = self
            .last_cleared_folders
            .iter()
            .filter(|fp| valid_folders.contains(*fp))
            .cloned()
            .collect();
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
        let Some(sec_idx) = self
            .sections
            .iter()
            .position(|s| s.folder_path == folder_path)
        else {
            return false;
        };
        let collapsing = if self.collapsed_folders.contains(folder_path) {
            self.collapsed_folders.remove(folder_path);
            false
        } else {
            self.collapsed_folders.insert(folder_path.to_string());
            true
        };
        if collapsing {
            if let CursorTarget::Photo(gidx) = self.cursor {
                if self
                    .photos
                    .get(gidx)
                    .map(|p| p.folder_path == folder_path)
                    .unwrap_or(false)
                {
                    self.cursor = CursorTarget::Folder(sec_idx);
                }
            }
        }
        self.rebuild_rows();
        true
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
                if any_expanded {
                    self.collapsed_folders.insert(fp.clone());
                } else {
                    self.collapsed_folders.remove(fp);
                }
            }
            if any_expanded {
                if let CursorTarget::Photo(gidx) = self.cursor {
                    if let Some(p) = self.photos.get(gidx) {
                        if self.collapsed_folders.contains(&p.folder_path) {
                            if let Some(sec_idx) = self
                                .sections
                                .iter()
                                .position(|s| s.folder_path == p.folder_path)
                            {
                                self.cursor = CursorTarget::Folder(sec_idx);
                            }
                        }
                    }
                }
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

    // ── 2D Keyboard Navigation Across Headers & Photo Rows ───────────────────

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
        let mut out = Vec::new();
        let mut photo_indices: Vec<usize> = self.selected_photos.iter().copied().collect();
        photo_indices.sort_unstable();
        for gidx in photo_indices {
            if let Some(p) = self.photos.get(gidx) {
                out.push(p.file_path.clone());
            }
        }
        for sec in &self.sections {
            if self.selected_folders.contains(&sec.folder_path) {
                out.push(sec.folder_path.clone());
            }
        }
        if out.is_empty() {
            match self.cursor {
                CursorTarget::Photo(gidx) => {
                    if let Some(p) = self.photos.get(gidx) {
                        out.push(p.file_path.clone());
                    }
                }
                CursorTarget::Folder(sec_idx) => {
                    if let Some(sec) = self.sections.get(sec_idx) {
                        out.push(sec.folder_path.clone());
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
                if let Some(p) = self.photos.get(gidx) {
                    if seen.insert(p.folder_path.clone()) {
                        dirs.push(p.folder_path.clone());
                    }
                }
            }
            if !dirs.is_empty() {
                return dirs;
            }
        }
        let cur = self.cursor_folder_path();
        if !cur.is_empty() {
            vec![cur]
        } else {
            Vec::new()
        }
    }

    /// Execute safe copy or move of `src_paths` into `dest_dir`, avoiding overwrites with ` (1)` suffixes.
    pub fn paste_into_dir(
        &mut self,
        src_paths: &[String],
        dest_dir: &str,
        is_cut: bool,
    ) -> Result<usize, String> {
        let dest_root = Path::new(dest_dir);
        if !dest_root.is_dir() {
            return Err(format!("Destination is not a directory: {dest_dir}"));
        }
        let canon_dest = fs::canonicalize(dest_root).unwrap_or_else(|_| dest_root.to_path_buf());
        let mut count = 0usize;

        for src_str in src_paths {
            let src = Path::new(src_str);
            if !src.exists() {
                continue;
            }
            let Some(file_name) = src.file_name() else {
                continue;
            };
            let canon_src = fs::canonicalize(src).unwrap_or_else(|_| src.to_path_buf());

            // Prevent pasting a directory into itself or its own descendant
            if canon_src.is_dir() && canon_dest.starts_with(&canon_src) {
                return Err(format!(
                    "Cannot paste folder '{}' inside itself",
                    file_name.to_string_lossy()
                ));
            }

            // If cutting into the exact same parent directory, skip no-op
            if is_cut && canon_src.parent() == Some(canon_dest.as_path()) {
                continue;
            }

            let target_path = unique_dest_path(&canon_dest, file_name);
            if is_cut {
                if fs::rename(&canon_src, &target_path).is_err() {
                    copy_path_recursive(&canon_src, &target_path)?;
                    if canon_src.is_dir() {
                        fs::remove_dir_all(&canon_src)
                            .map_err(|e| format!("Failed removing source dir: {e}"))?;
                    } else {
                        fs::remove_file(&canon_src)
                            .map_err(|e| format!("Failed removing source file: {e}"))?;
                    }
                }
            } else {
                copy_path_recursive(&canon_src, &target_path)?;
            }
            count += 1;
        }

        if count > 0 {
            let cur_file = self.current_photo().map(|p| p.file_path.clone());
            self.rescan_current_root(cur_file.as_deref(), None);
        }
        Ok(count)
    }

    // ── Directory Navigation (Alt+Up, Alt+Down, History) ─────────────────────

    pub fn go_up_directory(&mut self) -> bool {
        let Some(parent) = Path::new(&self.root_path).parent() else {
            return false;
        };
        let parent_str = parent.to_string_lossy().to_string();
        if parent_str == self.root_path {
            return false;
        }
        let prev_root = self.root_path.clone();
        self.view_mode = ViewMode::Overview;
        self.load_directory(&parent_str, true, None, Some(&prev_root))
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
        if !self.can_go_back() {
            return false;
        }
        let prev_dir = self.history[self.history_pos as usize].clone();
        self.history_pos -= 1;
        let target = self.history[self.history_pos as usize].clone();
        self.view_mode = ViewMode::Overview;
        self.load_directory(&target, false, None, Some(&prev_dir))
    }

    pub fn go_forward(&mut self) -> bool {
        if !self.can_go_forward() {
            return false;
        }
        self.history_pos += 1;
        let target = self.history[self.history_pos as usize].clone();
        self.view_mode = ViewMode::Overview;
        self.load_directory(&target, false, None, None)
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
        let clamped = size.clamp(96, 420);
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

fn unique_dest_path(dest_dir: &Path, file_name: &std::ffi::OsStr) -> PathBuf {
    let direct = dest_dir.join(file_name);
    if !direct.exists() {
        return direct;
    }
    let name_path = Path::new(file_name);
    let stem = name_path
        .file_stem()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| file_name.to_string_lossy().to_string());
    let ext = name_path
        .extension()
        .map(|e| format!(".{}", e.to_string_lossy()))
        .unwrap_or_default();

    for n in 1..10_000 {
        let candidate = dest_dir.join(format!("{stem} ({n}){ext}"));
        if !candidate.exists() {
            return candidate;
        }
    }
    direct
}

fn copy_path_recursive(src: &Path, dst: &Path) -> Result<(), String> {
    if src.is_dir() {
        fs::create_dir_all(dst).map_err(|e| format!("Failed creating dir: {e}"))?;
        let entries = fs::read_dir(src).map_err(|e| format!("Failed reading dir: {e}"))?;
        for entry in entries.flatten() {
            let child_src = entry.path();
            let child_dst = dst.join(entry.file_name());
            copy_path_recursive(&child_src, &child_dst)?;
        }
        Ok(())
    } else {
        fs::copy(src, dst)
            .map(|_| ())
            .map_err(|e| format!("Failed copying '{}': {e}", src.display()))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_natural_cmp_orders_numbers_humanly() {
        let mut names = vec!["img_10.png", "img_2.png", "img_1.png", "img_02.png", "alpha.png"];
        names.sort_by(|a, b| natural_cmp(a, b));
        assert_eq!(
            names,
            vec!["alpha.png", "img_1.png", "img_02.png", "img_2.png", "img_10.png"]
        );
    }

    #[test]
    fn test_selection_collapse_tree_and_paste() {
        let base = env::temp_dir().join(format!("photos_overview_v2_test_{}", std::process::id()));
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

        // Plain Arrow Left clears multi-selection and triggers undo banner!
        assert!(core.move_left_with_mode(NavMode::Normal));
        assert_eq!(core.total_selected_count(), 1);
        assert!(core.cleared_selection_banner_visible);
        assert_eq!(core.cleared_selection_count, 4);

        // Restore cleared selection brings back all 4 items!
        assert!(core.restore_cleared_selection());
        assert_eq!(core.total_selected_count(), 4);
        assert!(!core.cleared_selection_banner_visible);

        // Collapse current folder (root) with Alt+' -> cursor moves to Folder(0), photos hidden from rows
        assert!(core.toggle_collapse_selected_or_current());
        assert!(core.is_folder_collapsed(&core.root_path));
        assert_eq!(core.cursor, CursorTarget::Folder(0));
        // Expand again
        assert!(core.toggle_collapse_selected_or_current());
        assert!(!core.is_folder_collapsed(&core.root_path));

        // Paste file into ./sub_b safely (and verify collision suffix)
        let src = vec![core.photos[0].file_path.clone()];
        let dest_b = root.join("sub_b").to_string_lossy().to_string();
        let pasted1 = core.paste_into_dir(&src, &dest_b, false).unwrap();
        assert_eq!(pasted1, 1);
        let pasted2 = core.paste_into_dir(&src, &dest_b, false).unwrap();
        assert_eq!(pasted2, 1);
        assert!(root.join("sub_b/r_1.png").exists());
        assert!(root.join("sub_b/r_1 (1).png").exists());

        // File tree has root expanded + sub_a + sub_b
        assert!(core.tree_rows.len() >= 3);

        let _ = fs::remove_dir_all(&base);
    }
}
