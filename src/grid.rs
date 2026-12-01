//! What the photo grid shows, handed to C++ through a generated CXX bridge.
//!
//! The grid reads whole sections at once, typed, instead of asking for every
//! field of every row through the C interface. A signature over the content lets
//! the C++ side skip re-reading when nothing it shows has changed (regrouping
//! the core's rows for another column count, for instance).

use std::collections::hash_map::DefaultHasher;
use std::hash::{Hash, Hasher};

use crate::core::{AppCore, ModelRow};

#[cxx_qt::bridge]
pub mod ffi {
    /// A subfolder offered as a chip in its parent's header
    struct GridChild {
        name: String,
        path: String,
    }

    struct GridPhoto {
        index: i32,
        name: String,
        path: String,
        thumb: String,
    }

    /// A folder shown in the grid: its header and its photos
    struct GridSection {
        heading: String,
        folder_path: String,
        direct_count: i32,
        is_root: bool,
        section_index: i32,
        collapsed: bool,
        loading: bool,
        flattened: bool,
        children: Vec<GridChild>,
        photos: Vec<GridPhoto>,
    }

    extern "Rust" {
        type AppCore;

        /// The sections shown, in order, with their photos
        fn grid_sections(core: &AppCore) -> Vec<GridSection>;
        /// Changes exactly when what grid_sections returns changes
        fn grid_signature(core: &AppCore) -> u64;
        /// The folder of a row of the core's row list (as signals report rows)
        fn grid_row_folder(core: &AppCore, row: i32) -> String;
    }
}

use ffi::{GridChild, GridPhoto, GridSection};

fn grid_sections(core: &AppCore) -> Vec<GridSection> {
    let mut out: Vec<GridSection> = Vec::new();
    for row in &core.rows {
        match row {
            ModelRow::Header { section_index } => {
                let Some(sec) = core.sections.get(*section_index) else {
                    continue;
                };
                out.push(GridSection {
                    heading: sec.heading.clone(),
                    folder_path: sec.folder_path.clone(),
                    direct_count: sec.photo_indices.len() as i32,
                    is_root: sec.is_root,
                    section_index: *section_index as i32,
                    collapsed: core.collapsed_folders.contains(&sec.folder_path),
                    loading: sec.is_loading,
                    flattened: sec.is_flattened,
                    children: sec
                        .child_dirs
                        .iter()
                        .map(|c| GridChild {
                            name: c.name.clone(),
                            path: c.path.clone(),
                        })
                        .collect(),
                    photos: Vec::new(),
                });
            }
            ModelRow::Photos { photo_indices, .. } => {
                let Some(section) = out.last_mut() else {
                    continue;
                };
                section.photos.extend(photo_indices.iter().filter_map(|&i| {
                    core.photos.get(i).map(|p| GridPhoto {
                        index: p.global_index as i32,
                        name: p.file_name.clone(),
                        path: p.file_path.clone(),
                        thumb: p.thumb_url.clone(),
                    })
                }));
            }
        }
    }
    out
}

fn grid_signature(core: &AppCore) -> u64 {
    let mut hasher = DefaultHasher::new();
    for row in &core.rows {
        match row {
            ModelRow::Header { section_index } => {
                0u8.hash(&mut hasher);
                if let Some(sec) = core.sections.get(*section_index) {
                    sec.heading.hash(&mut hasher);
                    sec.folder_path.hash(&mut hasher);
                    sec.photo_indices.len().hash(&mut hasher);
                    sec.is_root.hash(&mut hasher);
                    section_index.hash(&mut hasher);
                    core.collapsed_folders.contains(&sec.folder_path).hash(&mut hasher);
                    sec.is_loading.hash(&mut hasher);
                    sec.is_flattened.hash(&mut hasher);
                    for c in &sec.child_dirs {
                        c.name.hash(&mut hasher);
                        c.path.hash(&mut hasher);
                    }
                }
            }
            // Row boundaries are left out on purpose: they follow the column count
            ModelRow::Photos { photo_indices, .. } => {
                for &i in photo_indices {
                    if let Some(p) = core.photos.get(i) {
                        p.global_index.hash(&mut hasher);
                        p.file_path.hash(&mut hasher);
                        p.thumb_url.hash(&mut hasher);
                    }
                }
            }
        }
    }
    hasher.finish()
}

fn grid_row_folder(core: &AppCore, row: i32) -> String {
    let section = match core.rows.get(row.max(0) as usize) {
        Some(ModelRow::Header { section_index }) | Some(ModelRow::Photos { section_index, .. }) => {
            *section_index
        }
        None => return String::new(),
    };
    core.sections
        .get(section)
        .map(|s| s.folder_path.clone())
        .unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn signature_ignores_column_grouping() {
        let dir = std::env::temp_dir().join(format!("po-grid-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(dir.join("a")).unwrap();
        for i in 0..7 {
            std::fs::write(dir.join(format!("a/{i}.png")), b"x").unwrap();
        }
        let exts = ["png".to_string()].into_iter().collect();
        let mut core = AppCore::new(exts);
        core.blocking = true;
        core.init_target(Some(dir.to_str().unwrap()));

        let before = grid_signature(&core);
        let sections = grid_sections(&core);
        assert_eq!(sections.iter().map(|s| s.photos.len()).sum::<usize>(), 7);

        core.columns = 3;
        core.rebuild_rows();
        assert_eq!(grid_signature(&core), before, "regrouping rows is not a change");

        let first = sections.iter().find(|s| !s.photos.is_empty()).unwrap().folder_path.clone();
        core.collapsed_folders.insert(first);
        core.rebuild_rows();
        assert_ne!(grid_signature(&core), before, "collapsing is a change");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
