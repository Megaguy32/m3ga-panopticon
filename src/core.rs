//! Pure Rust core for recursive `ls -R` folder scanning, virtualized grid row layout,
//! 2D keyboard navigation across folder sections, directory history, and persistent zoom.

use std::cmp::Ordering;
use std::collections::HashSet;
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
            out.push(char::from_digit((b >> 4) as u32, 16).unwrap().to_ascii_uppercase());
            out.push(char::from_digit((b & 0x0f) as u32, 16).unwrap().to_ascii_uppercase());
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
            // Skip leading zeros while remembering run start for tie-breaking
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
                    // More leading zeros come first if numeric values are equal (e.g. "01" < "1")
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
            // Compare UTF-8 chars case-insensitively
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
    pub photo_row: usize,
    pub col: usize,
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
    pub photo_rows: Vec<Vec<usize>>,
    pub photo_positions: Vec<PhotoGridPos>,

    pub cell_size: i32,
    pub columns: usize,

    pub view_mode: ViewMode,
    pub current_index: i32,
    pub preferred_col: usize,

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
            photo_rows: Vec::new(),
            photo_positions: Vec::new(),
            cell_size: 180,
            columns: 5,
            view_mode: ViewMode::Overview,
            current_index: -1,
            preferred_col: 0,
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
                // Symlink cycle detected — skip safely!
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
            // Do not traverse symlinked directories unless explicitly root, to match safe ls -R behavior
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
                global_index: 0, // assigned during filter/flatten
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

        self.set_current_index(target_idx, true);
    }

    pub fn set_search_query(&mut self, query: &str) {
        let trimmed = query.to_string();
        if trimmed == self.search_query {
            return;
        }
        let prev_file = self.current_photo().map(|p| p.file_path.clone());
        self.search_query = trimmed;
        let norm_root = self.root_path.clone();
        if norm_root.is_empty() {
            return;
        }
        let mut raw_sections = Vec::new();
        let mut visited = HashSet::new();
        self.scan_dir_recursive(
            Path::new(&norm_root),
            ".",
            true,
            &mut visited,
            &mut raw_sections,
        );
        self.rebuild_filtered_model_from_raw(raw_sections, prev_file.as_deref(), None);
    }

    pub fn rebuild_rows(&mut self) {
        let cols = self.columns.max(1);
        self.rows.clear();
        self.photo_rows.clear();
        self.photo_positions.clear();
        self.photo_positions
            .resize(self.photos.len(), PhotoGridPos::default());

        for (sec_idx, sec) in self.sections.iter().enumerate() {
            let header_row = self.rows.len();
            self.rows.push(ModelRow::Header {
                section_index: sec_idx,
            });

            for chunk in sec.photo_indices.chunks(cols) {
                let list_row = self.rows.len();
                let photo_row = self.photo_rows.len();
                let vec_chunk = chunk.to_vec();
                for (col_idx, &gidx) in vec_chunk.iter().enumerate() {
                    self.photo_positions[gidx] = PhotoGridPos {
                        list_row,
                        header_row,
                        photo_row,
                        col: col_idx,
                    };
                }
                self.photo_rows.push(vec_chunk.clone());
                self.rows.push(ModelRow::Photos {
                    section_index: sec_idx,
                    photo_indices: vec_chunk,
                });
            }
        }
    }

    pub fn set_current_index(&mut self, idx: i32, update_preferred_col: bool) -> bool {
        let clamped = if self.photos.is_empty() {
            -1
        } else {
            idx.clamp(0, (self.photos.len() as i32) - 1)
        };
        let changed = clamped != self.current_index;
        self.current_index = clamped;
        if clamped >= 0 && update_preferred_col {
            if let Some(pos) = self.photo_positions.get(clamped as usize) {
                self.preferred_col = pos.col;
            }
        }
        changed
    }

    pub fn current_grid_pos(&self) -> Option<PhotoGridPos> {
        if self.current_index >= 0 {
            self.photo_positions.get(self.current_index as usize).copied()
        } else {
            None
        }
    }

    // ── 2D Keyboard Navigation Across Rows & Subfolder Sections ──────────────

    pub fn move_left(&mut self) -> bool {
        if self.current_index > 0 {
            self.set_current_index(self.current_index - 1, true);
            true
        } else {
            false
        }
    }

    pub fn move_right(&mut self) -> bool {
        if self.current_index >= 0 && (self.current_index as usize) + 1 < self.photos.len() {
            self.set_current_index(self.current_index + 1, true);
            true
        } else {
            false
        }
    }

    pub fn move_up(&mut self) -> bool {
        let Some(pos) = self.current_grid_pos() else {
            return false;
        };
        if pos.photo_row == 0 {
            return false;
        }
        let target_row = &self.photo_rows[pos.photo_row - 1];
        let col = self.preferred_col.min(target_row.len() - 1);
        let target_idx = target_row[col] as i32;
        self.set_current_index(target_idx, false);
        true
    }

    pub fn move_down(&mut self) -> bool {
        let Some(pos) = self.current_grid_pos() else {
            return false;
        };
        if pos.photo_row + 1 >= self.photo_rows.len() {
            return false;
        }
        let target_row = &self.photo_rows[pos.photo_row + 1];
        let col = self.preferred_col.min(target_row.len() - 1);
        let target_idx = target_row[col] as i32;
        self.set_current_index(target_idx, false);
        true
    }

    pub fn jump_rows(&mut self, delta: isize) -> bool {
        let Some(pos) = self.current_grid_pos() else {
            return false;
        };
        if self.photo_rows.is_empty() {
            return false;
        }
        let max_row = (self.photo_rows.len() as isize) - 1;
        let next_row = ((pos.photo_row as isize) + delta).clamp(0, max_row) as usize;
        if next_row == pos.photo_row {
            return false;
        }
        let target_row = &self.photo_rows[next_row];
        let col = self.preferred_col.min(target_row.len() - 1);
        let target_idx = target_row[col] as i32;
        self.set_current_index(target_idx, false);
        true
    }

    pub fn move_home(&mut self) -> bool {
        if !self.photos.is_empty() {
            self.set_current_index(0, true);
            true
        } else {
            false
        }
    }

    pub fn move_end(&mut self) -> bool {
        if !self.photos.is_empty() {
            self.set_current_index((self.photos.len() as i32) - 1, true);
            true
        } else {
            false
        }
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
        let Some(cur) = self.current_photo() else {
            return false;
        };
        if cur.folder_path == self.root_path {
            return false;
        }
        let target_folder = cur.folder_path.clone();
        let target_file = cur.file_path.clone();
        self.view_mode = ViewMode::Overview;
        self.load_directory(&target_folder, true, Some(&target_file), None)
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
        let usable = (width - 28).max(1);
        let new_cols = (usable / (self.cell_size + 10)).max(1) as usize;
        if new_cols != self.columns {
            self.columns = new_cols;
            self.rebuild_rows();
            if let Some(pos) = self.current_grid_pos() {
                self.preferred_col = pos.col;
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
            let usable = (viewport_width - 28).max(1);
            self.columns = (usable / (self.cell_size + 10)).max(1) as usize;
        }
        self.rebuild_rows();
        if let Some(pos) = self.current_grid_pos() {
            self.preferred_col = pos.col;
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

use std::env;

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
    fn test_recursive_sections_grid_nav_and_persistent_zoom() {
        let base = env::temp_dir().join(format!("photos_overview_rust_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let root = base.join("gallery");
        fs::create_dir_all(root.join("sub_a/nested")).unwrap();
        fs::create_dir_all(root.join("sub_b")).unwrap();

        fs::write(base.join("parent.png"), b"fake").unwrap();
        for i in 1..=5 {
            fs::write(root.join(format!("r_{i}.png")), b"fake").unwrap();
        }
        fs::write(root.join("sub_a/a_1.png"), b"fake").unwrap();
        fs::write(root.join("sub_a/a_2.png"), b"fake").unwrap();
        fs::write(root.join("sub_a/nested/n_2.png"), b"fake").unwrap();
        fs::write(root.join("sub_a/nested/n_10.png"), b"fake").unwrap();
        fs::write(root.join("sub_b/b_1.png"), b"fake").unwrap();

        let mut core = AppCore::new(HashSet::new());
        core.columns = 4;
        core.init_target(Some(root.to_str().unwrap()));

        let headings: Vec<&str> = core.sections.iter().map(|s| s.heading.as_str()).collect();
        assert_eq!(headings, vec![".:", "./sub_a:", "./sub_a/nested:", "./sub_b:"]);
        assert_eq!(core.photos.len(), 10);
        assert_eq!(core.photos[7].file_name, "n_2.png");
        assert_eq!(core.photos[8].file_name, "n_10.png");

        // Move Right to col 1, Down to partial row [4], Down across header to ./sub_a col 1 -> index 6
        assert!(core.move_right());
        assert_eq!(core.current_index, 1);
        assert!(core.move_down());
        assert_eq!(core.current_index, 4);
        assert!(core.move_down());
        assert_eq!(core.current_index, 6);
        assert!(core.move_up());
        assert_eq!(core.current_index, 4);
        assert!(core.move_up());
        assert_eq!(core.current_index, 1);

        // Persistent 200% zoom across Left/Right transitions
        core.set_explicit_zoom(2.0);
        assert_eq!(core.zoom_mode, ZoomMode::Explicit);
        assert!((core.zoom_factor - 2.0).abs() < 1e-9);
        assert!(core.move_right());
        assert_eq!(core.zoom_mode, ZoomMode::Explicit);
        assert!((core.zoom_factor - 2.0).abs() < 1e-9);

        // Alt+Up ascends to parent directory
        assert!(core.go_up_directory());
        assert_eq!(core.photos.len(), 11);

        let _ = fs::remove_dir_all(&base);
    }
}
