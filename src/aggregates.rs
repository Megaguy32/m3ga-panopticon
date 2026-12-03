//! The aggregates made so far: flat views over hand-picked images and folders, kept for the session so that
//! they can be named, listed with their age, and opened again. They live in memory only: a list this short,
//! of things that are quick to make again, is not worth a file to keep in step.

use std::time::{SystemTime, UNIX_EPOCH};

use crate::model::Aggregate;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SavedAggregate {
    pub id: u64,
    pub name: String,
    /// The prime folder it was made in
    pub root: String,
    pub spec: Aggregate,
    /// Milliseconds since the Unix epoch
    pub created_ms: i64,
}

#[derive(Debug, Default)]
pub struct AggregateBook {
    /// Newest first
    pub items: Vec<SavedAggregate>,
    next_id: u64,
}

pub fn now_ms() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as i64)
        .unwrap_or(0)
}

impl AggregateBook {
    /// Adds an aggregate (or finds the one already made from the same things), returning its id
    pub fn add(&mut self, root: &str, spec: &Aggregate) -> u64 {
        if let Some(found) = self
            .items
            .iter()
            .find(|a| a.root == root && &a.spec == spec)
        {
            return found.id;
        }
        let id = self.next_id;
        self.next_id += 1;
        let name = format!("Aggregate {}", id + 1);
        self.items.insert(
            0,
            SavedAggregate {
                id,
                name,
                root: root.to_string(),
                spec: spec.clone(),
                created_ms: now_ms(),
            },
        );
        id
    }

    pub fn get(&self, id: u64) -> Option<&SavedAggregate> {
        self.items.iter().find(|a| a.id == id)
    }

    pub fn id_of(&self, root: &str, spec: &Aggregate) -> Option<u64> {
        self.items
            .iter()
            .find(|a| a.root == root && &a.spec == spec)
            .map(|a| a.id)
    }

    pub fn rename(&mut self, id: u64, name: &str) -> bool {
        let name = name.trim();
        if name.is_empty() {
            return false;
        }
        match self.items.iter_mut().find(|a| a.id == id) {
            Some(a) if a.name != name => {
                a.name = name.to_string();
                true
            }
            _ => false,
        }
    }

    pub fn remove(&mut self, id: u64) -> bool {
        let before = self.items.len();
        self.items.retain(|a| a.id != id);
        self.items.len() != before
    }
}

/// How an aggregate's contents read in a list: "2 folders, 1 photo"
pub fn summary(spec: &Aggregate) -> String {
    let plural =
        |n: usize, one: &str, many: &str| format!("{n} {}", if n == 1 { one } else { many });
    let mut parts = Vec::new();
    if !spec.folders.is_empty() {
        let suffix = if spec.recursive {
            " (with subfolders)"
        } else {
            ""
        };
        parts.push(format!(
            "{}{suffix}",
            plural(spec.folders.len(), "folder", "folders")
        ));
    }
    if !spec.photos.is_empty() {
        parts.push(plural(spec.photos.len(), "photo", "photos"));
    }
    parts.join(", ")
}

#[cfg(test)]
mod tests {
    use super::*;

    fn spec(folders: &[&str], photos: &[&str]) -> Aggregate {
        Aggregate {
            folders: folders.iter().map(|s| s.to_string()).collect(),
            photos: photos.iter().map(|s| s.to_string()).collect(),
            recursive: true,
        }
    }

    #[test]
    fn aggregates_are_named_found_again_renamed_and_removed() {
        let mut book = AggregateBook::default();
        let a = book.add("/p", &spec(&["/p/a"], &[]));
        let b = book.add("/p", &spec(&[], &["/p/x.png"]));
        assert_ne!(a, b);
        assert_eq!(book.items[0].id, b, "newest first");
        assert_eq!(
            book.add("/p", &spec(&["/p/a"], &[])),
            a,
            "the same things are one aggregate"
        );
        assert_eq!(book.items.len(), 2);
        assert!(book.rename(a, "  Trip  "));
        assert_eq!(book.get(a).unwrap().name, "Trip");
        assert!(!book.rename(a, "   "));
        assert_eq!(book.id_of("/p", &spec(&["/p/a"], &[])), Some(a));
        assert!(book.remove(b));
        assert!(!book.remove(b));
    }

    #[test]
    fn summary_reads_well() {
        assert_eq!(
            summary(&spec(&["a", "b"], &["x"])),
            "2 folders (with subfolders), 1 photo"
        );
        assert_eq!(summary(&spec(&[], &["x", "y"])), "2 photos");
    }
}
