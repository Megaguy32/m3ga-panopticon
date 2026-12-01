//! What the photo grid shows, handed to C++ through the generated bridge in core_api.rs.
//!
//! The grid reads whole sections at once, typed, instead of asking for every
//! field of every row through the C interface. A signature over the content lets
//! the C++ side skip re-reading when nothing it shows has changed (regrouping
//! the core's rows for another column count, for instance).

use std::collections::hash_map::DefaultHasher;
use std::hash::{Hash, Hasher};

use crate::core::{AppCore, ModelRow};

use cxx_qt_lib::QString;

use crate::core_api::{GridChild, GridPhoto, GridSection};

pub(crate) fn grid_sections(core: &AppCore) -> Vec<GridSection> {
    let mut out: Vec<GridSection> = Vec::new();
    for row in &core.rows {
        match row {
            ModelRow::Header { section_index } => {
                let Some(sec) = core.sections.get(*section_index) else {
                    continue;
                };
                out.push(GridSection {
                    heading: QString::from(&sec.heading),
                    folder_path: QString::from(&sec.folder_path),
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
                            name: QString::from(&c.name),
                            path: QString::from(&c.path),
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
                        name: QString::from(&p.file_name),
                        path: QString::from(&p.file_path),
                        thumb: QString::from(&p.thumb_url),
                    })
                }));
            }
        }
    }
    out
}

pub(crate) fn grid_signature(core: &AppCore) -> u64 {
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

pub(crate) fn grid_row_folder(core: &AppCore, row: i32) -> QString {
    let section = match core.rows.get(row.max(0) as usize) {
        Some(ModelRow::Header { section_index }) | Some(ModelRow::Photos { section_index, .. }) => {
            *section_index
        }
        None => return QString::default(),
    };
    core.sections
        .get(section)
        .map(|s| QString::from(&s.folder_path))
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

        let first = String::from(&sections.iter().find(|s| !s.photos.is_empty()).unwrap().folder_path);
        core.collapsed_folders.insert(first);
        core.rebuild_rows();
        assert_ne!(grid_signature(&core), before, "collapsing is a change");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
