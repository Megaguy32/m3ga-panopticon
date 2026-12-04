//! A rename keeps the focus: the cursor, the selection and what is folded or flattened are carried over from the
//! old names to the new ones. The listings with the new names may be shown before or after the rename reports
//! that it is done, so the focus is remembered when the rename is asked for and put back when both are known.

use std::collections::{HashMap, HashSet};
use std::path::Path;
use std::time::{Duration, Instant};

use crate::core::{AppCore, CursorTarget};
use crate::model::Place;

/// How long to wait for the new names to appear in the listings
const PATIENCE: Duration = Duration::from_secs(30);

#[derive(Clone, Debug, Default)]
pub struct RenameHold {
    cursor: Option<String>,
    photos: Vec<String>,
    folders: Vec<String>,
    tree: Option<String>,
    from_tree: bool,
}

/// `path` after the renames, if one of them took it or a folder it is in
fn moved(path: &str, pairs: &[(String, String)]) -> Option<String> {
    pairs.iter().find_map(|(old, new)| {
        let rest = path.strip_prefix(old.as_str())?;
        (rest.is_empty() || rest.starts_with('/')).then(|| format!("{new}{rest}"))
    })
}

fn carry(path: &mut String, pairs: &[(String, String)]) {
    if let Some(new) = moved(path, pairs) {
        *path = new;
    }
}

fn carry_set(set: &mut HashSet<String>, pairs: &[(String, String)]) {
    if set.iter().any(|p| moved(p, pairs).is_some()) {
        *set = set.drain().map(|p| moved(&p, pairs).unwrap_or(p)).collect();
    }
}

impl AppCore {
    /// A rename is about to be asked for, of items in the view or in the folder panel.
    pub fn rename_asked(&mut self, from_tree: bool) {
        self.rename_asked = Some(RenameHold {
            cursor: self.place_of(self.cursor).map(|place| match place {
                Place::Photo(path) | Place::Folder(path) => path,
            }),
            photos: self
                .selected_photos
                .iter()
                .filter_map(|&i| self.photos.get(i))
                .map(|p| p.file_path.to_string())
                .collect(),
            folders: self.selected_folders.iter().cloned().collect(),
            tree: self.tree_current_path().map(str::to_string),
            from_tree,
        });
    }

    /// It happened: `old[i]` is now `new[i]`.
    pub fn rename_done(&mut self, old: &[String], new: &[String]) {
        let pairs: Vec<(String, String)> = old
            .iter()
            .zip(new)
            .filter(|(a, b)| a != b)
            .map(|(a, b)| (a.clone(), b.clone()))
            .collect();
        let Some(mut hold) = self.rename_asked.take() else {
            return;
        };
        if pairs.is_empty() {
            return;
        }
        let unmoved_cursor = hold
            .cursor
            .as_ref()
            .is_none_or(|c| moved(c, &pairs).is_none());
        // The focus goes to a renamed item, also when the cursor was elsewhere
        if !hold.from_tree && unmoved_cursor {
            hold.cursor = Some(pairs[0].1.clone());
        }
        for path in hold
            .cursor
            .iter_mut()
            .chain(hold.tree.iter_mut())
            .chain(hold.photos.iter_mut())
            .chain(hold.folders.iter_mut())
        {
            carry(path, &pairs);
        }

        carry_set(&mut self.flattened_folders, &pairs);
        carry_set(&mut self.collapsed_folders, &pairs);
        carry_set(&mut self.tree_expanded, &pairs);
        let specs = self.aggregate.iter_mut().chain(
            self.aggregate_book
                .items
                .iter_mut()
                .map(|item| &mut item.spec),
        );
        for spec in specs {
            for path in spec.photos.iter_mut().chain(spec.folders.iter_mut()) {
                carry(path, &pairs);
            }
        }

        self.renamed = Some((hold, Instant::now()));
        let parents: HashSet<String> = pairs
            .iter()
            .flat_map(|(a, b)| [a, b])
            .filter_map(|p| Path::new(p).parent())
            .map(|p| p.to_string_lossy().to_string())
            .collect();
        for dir in parents {
            self.directory_changed(&dir, false);
        }
        self.refresh_pending = true;
        self.restore_renamed();
    }

    /// Puts the focus back on what was renamed, as far as it is on screen yet.
    pub fn restore_renamed(&mut self) {
        let Some((hold, since)) = self.renamed.clone() else {
            return;
        };
        if since.elapsed() > PATIENCE {
            self.renamed = None;
            return;
        }
        let mut complete = true;
        if let Some(tree) = hold.tree.as_ref().filter(|_| hold.from_tree) {
            let path = Path::new(tree);
            let listed = path
                .parent()
                .zip(path.file_name())
                .is_some_and(|(dir, name)| {
                    self.listings
                        .get(dir.to_string_lossy().as_ref())
                        .is_some_and(|l| l.subdirs.iter().any(|s| name == s.as_str()))
                });
            if listed {
                self.reveal_in_tree(tree);
            } else {
                complete = false;
            }
        }
        let photos: HashMap<&str, usize> = self
            .photos
            .iter()
            .enumerate()
            .map(|(i, p)| (&*p.file_path, i))
            .collect();
        let folders: HashMap<&str, usize> = self
            .sections
            .iter()
            .enumerate()
            .map(|(i, s)| (s.folder_path.as_str(), i))
            .collect();
        let cursor = hold.cursor.as_deref().and_then(|path| {
            photos
                .get(path)
                .map(|&i| CursorTarget::Photo(i))
                .or_else(|| folders.get(path).map(|&s| CursorTarget::Folder(s)))
        });
        let Some(cursor) = cursor else {
            return;
        };
        // A renamed folder's header is selected as a folder whatever it was listed as
        let wanted = hold.photos.iter().chain(&hold.folders);
        let mut selected_photos = HashSet::new();
        let mut selected_folders = HashSet::new();
        for path in wanted {
            if let Some(&i) = photos.get(path.as_str()) {
                selected_photos.insert(i);
            } else if folders.contains_key(path.as_str()) {
                selected_folders.insert(path.clone());
            } else {
                complete = false;
            }
        }
        drop((photos, folders));
        if complete {
            self.renamed = None;
        }
        if cursor == self.cursor
            && selected_photos == self.selected_photos
            && selected_folders == self.selected_folders
        {
            return;
        }
        self.cursor = cursor;
        self.selection_anchor = cursor;
        self.selected_photos = selected_photos;
        self.selected_folders = selected_folders;
        if let CursorTarget::Photo(i) = cursor {
            self.current_index = i as i32;
            if let Some(pos) = self.photo_positions.get(i).filter(|p| p.visible) {
                self.preferred_col = pos.col;
            }
        } else {
            self.current_index = -1;
        }
        self.rename_shown = true;
    }

    /// True once after a rename has moved the focus: the view has to go there.
    pub fn take_rename_shown(&mut self) -> bool {
        std::mem::take(&mut self.rename_shown)
    }
}
