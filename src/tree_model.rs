//! The folders panel's list model, a QAbstractListModel written in Rust with CXX-Qt.

use core::pin::Pin;

use cxx_qt::CxxQtType;
use cxx_qt_lib::{
    QByteArray, QHash, QHashPair_i32_QByteArray, QModelIndex, QString, QVariant, QVector,
};

use crate::core::TreeRow;

#[cxx_qt::bridge]
pub mod qobject {
    unsafe extern "C++Qt" {
        include!(<QtCore/QAbstractListModel>);
        #[qobject]
        type QAbstractListModel;
    }

    unsafe extern "C++" {
        include!("cxx-qt-lib/qhash.h");
        type QHash_i32_QByteArray = cxx_qt_lib::QHash<cxx_qt_lib::QHashPair_i32_QByteArray>;
        include!("cxx-qt-lib/qvariant.h");
        type QVariant = cxx_qt_lib::QVariant;
        include!("cxx-qt-lib/qmodelindex.h");
        type QModelIndex = cxx_qt_lib::QModelIndex;
        include!("cxx-qt-lib/qvector.h");
        type QVector_i32 = cxx_qt_lib::QVector<i32>;
        include!("cxx-qt-lib/qstring.h");
        type QString = cxx_qt_lib::QString;
    }

    extern "RustQt" {
        #[qobject]
        #[base = QAbstractListModel]
        type FolderTreeModel = super::FolderTreeModelRust;
    }

    impl cxx_qt::Initialize for FolderTreeModel {}

    // What QAbstractListModel asks of a model
    unsafe extern "RustQt" {
        #[cxx_override]
        #[cxx_name = "rowCount"]
        fn row_count(self: &FolderTreeModel, parent: &QModelIndex) -> i32;

        #[cxx_override]
        fn data(self: &FolderTreeModel, index: &QModelIndex, role: i32) -> QVariant;

        #[cxx_override]
        #[cxx_name = "roleNames"]
        fn role_names(self: &FolderTreeModel) -> QHash_i32_QByteArray;
    }

    // What it provides
    unsafe extern "RustQt" {
        #[inherit]
        #[qsignal]
        #[cxx_name = "dataChanged"]
        fn data_changed(
            self: Pin<&mut FolderTreeModel>,
            top_left: &QModelIndex,
            bottom_right: &QModelIndex,
            roles: &QVector_i32,
        );

        #[inherit]
        fn index(
            self: &FolderTreeModel,
            row: i32,
            column: i32,
            parent: &QModelIndex,
        ) -> QModelIndex;

        #[inherit]
        #[cxx_name = "beginInsertRows"]
        unsafe fn begin_insert_rows(
            self: Pin<&mut FolderTreeModel>,
            parent: &QModelIndex,
            first: i32,
            last: i32,
        );
        #[inherit]
        #[cxx_name = "endInsertRows"]
        unsafe fn end_insert_rows(self: Pin<&mut FolderTreeModel>);
        #[inherit]
        #[cxx_name = "beginRemoveRows"]
        unsafe fn begin_remove_rows(
            self: Pin<&mut FolderTreeModel>,
            parent: &QModelIndex,
            first: i32,
            last: i32,
        );
        #[inherit]
        #[cxx_name = "endRemoveRows"]
        unsafe fn end_remove_rows(self: Pin<&mut FolderTreeModel>);
    }

    extern "RustQt" {
        /// Re-reads the rows from the core, inserting and removing only what
        /// changed so that the view keeps its scroll position
        #[qinvokable]
        fn sync(self: Pin<&mut FolderTreeModel>);

        /// The folder of a row, or an empty string
        #[qinvokable]
        #[cxx_name = "pathAt"]
        fn path_at(self: &FolderTreeModel, row: i32) -> QString;
    }
}

use qobject::FolderTreeModel;

// Roles, numbered from Qt::UserRole + 1 as before
const NAME: i32 = 257;
const PATH: i32 = 258;
const REL_PATH: i32 = 259;
const DEPTH: i32 = 260;
const HAS_CHILDREN: i32 = 261;
const IS_EXPANDED: i32 = 262;
const PHOTO_COUNT: i32 = 263;
const IS_LOCATION: i32 = 264;
const IS_LOADING: i32 = 265;

#[derive(Default)]
pub struct FolderTreeModelRust {
    rows: Vec<TreeRow>,
}

impl qobject::FolderTreeModel {
    fn row_count(&self, parent: &QModelIndex) -> i32 {
        if parent.is_valid() {
            0
        } else {
            self.rows.len() as i32
        }
    }

    fn data(&self, index: &QModelIndex, role: i32) -> QVariant {
        let Some(row) = usize::try_from(index.row())
            .ok()
            .and_then(|i| self.rows.get(i))
        else {
            return QVariant::default();
        };
        match role {
            NAME => QVariant::from(&QString::from(&row.name)),
            PATH => QVariant::from(&QString::from(&row.path)),
            REL_PATH => QVariant::from(&QString::from(&row.rel_path)),
            DEPTH => QVariant::from(&row.depth),
            HAS_CHILDREN => QVariant::from(&row.has_children),
            IS_EXPANDED => QVariant::from(&row.is_expanded),
            PHOTO_COUNT => QVariant::from(&row.direct_photo_count),
            IS_LOCATION => QVariant::from(&row.is_location),
            IS_LOADING => QVariant::from(&row.is_loading),
            _ => QVariant::default(),
        }
    }

    fn role_names(&self) -> QHash<QHashPair_i32_QByteArray> {
        let mut roles = QHash::<QHashPair_i32_QByteArray>::default();
        for (role, name) in [
            (NAME, "name"),
            (PATH, "path"),
            (REL_PATH, "relPath"),
            (DEPTH, "depth"),
            (HAS_CHILDREN, "hasChildren"),
            (IS_EXPANDED, "isExpanded"),
            (PHOTO_COUNT, "photoCount"),
            (IS_LOCATION, "isLocation"),
            (IS_LOADING, "isLoading"),
        ] {
            roles.insert(role, QByteArray::from(name));
        }
        roles
    }

    fn path_at(&self, row: i32) -> QString {
        usize::try_from(row)
            .ok()
            .and_then(|i| self.rows.get(i))
            .map(|r| QString::from(&r.path))
            .unwrap_or_default()
    }

    fn sync(mut self: Pin<&mut Self>) {
        let next: Vec<TreeRow> =
            crate::with_core(|core| core.tree_rows.clone()).unwrap_or_default();
        let old_len = self.rows.len();
        let new_len = next.len();
        // Rows kept at both ends; only the middle is replaced
        let head = self
            .rows
            .iter()
            .zip(&next)
            .take_while(|(a, b)| a.path == b.path)
            .count();
        let tail = self.rows[head..]
            .iter()
            .rev()
            .zip(next[head..].iter().rev())
            .take_while(|(a, b)| a.path == b.path)
            .count();
        let root = QModelIndex::default();
        if old_len - head - tail > 0 {
            unsafe {
                self.as_mut()
                    .begin_remove_rows(&root, head as i32, (old_len - tail - 1) as i32);
            }
            self.as_mut().rust_mut().rows.drain(head..old_len - tail);
            unsafe {
                self.as_mut().end_remove_rows();
            }
        }
        if new_len - head - tail > 0 {
            unsafe {
                self.as_mut()
                    .begin_insert_rows(&root, head as i32, (new_len - tail - 1) as i32);
            }
            let middle: Vec<TreeRow> = next[head..new_len - tail].to_vec();
            self.as_mut().rust_mut().rows.splice(head..head, middle);
            unsafe {
                self.as_mut().end_insert_rows();
            }
        }
        // Kept rows may still have changed (counts, expansion, loading)
        self.as_mut().rust_mut().rows = next;
        if new_len > 0 {
            let first = self.index(0, 0, &root);
            let last = self.index(new_len as i32 - 1, 0, &root);
            self.as_mut()
                .data_changed(&first, &last, &QVector::<i32>::default());
        }
    }
}

// The model is created by the C++ controller with no further set-up
impl cxx_qt::Initialize for FolderTreeModel {
    fn initialize(self: Pin<&mut Self>) {
        self.sync();
    }
}
