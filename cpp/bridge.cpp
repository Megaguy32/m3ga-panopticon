#include "bridge.h"

#include <cmath>
#include <list>
#include <utility>
#include <vector>

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImageIOHandler>
#include <QImageReader>
#include <QKeyEvent>
#include <QMetaObject>
#include <QMimeData>
#include <QMutexLocker>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <KAboutData>
#include <KIconTheme>

// ── Extern "C" Rust Core FFI Declarations ────────────────────────────────────

using WriteStrFn = void (*)(void *ctx, const uint8_t *ptr, size_t len);

extern "C" {
void rust_core_add_ext(void *cfg_ptr, const uint8_t *ptr, size_t len);
void *rust_core_create_from_cfg(void *cfg_ptr);
void rust_core_destroy(void *core_ptr);

void rust_core_root_path(const AppCore *core, WriteStrFn cb, void *ctx);
void rust_core_root_name(const AppCore *core, WriteStrFn cb, void *ctx);
void rust_core_search_query(const AppCore *core, WriteStrFn cb, void *ctx);
bool rust_core_can_go_up(const AppCore *core);
bool rust_core_can_go_back(const AppCore *core);
bool rust_core_can_go_forward(const AppCore *core);
size_t rust_core_breadcrumbs_count(const AppCore *core);
void rust_core_breadcrumb_at(const AppCore *core, size_t idx, WriteStrFn cb, void *label_ctx, void *path_ctx);

bool rust_core_is_viewer_mode(const AppCore *core);
bool rust_core_recursive(const AppCore *core);
bool rust_core_show_empty_folders(const AppCore *core);
int32_t rust_core_total_photos(const AppCore *core);
int32_t rust_core_total_sections(const AppCore *core);
int32_t rust_core_cell_size(const AppCore *core);
int32_t rust_core_columns(const AppCore *core);

int32_t rust_core_current_index(const AppCore *core);
int32_t rust_core_cursor_photo_index(const AppCore *core);
void rust_core_cursor_folder_path(const AppCore *core, WriteStrFn cb, void *ctx);
void rust_core_current_photo_info(
    const AppCore *core,
    WriteStrFn cb,
    void *name_ctx,
    void *path_ctx,
    void *rel_ctx,
    void *folder_ctx,
    void *full_url_ctx,
    void *size_ctx
);
bool rust_core_current_grid_rows(const AppCore *core, int32_t *out_list_row, int32_t *out_header_row);

int32_t rust_core_selected_count(const AppCore *core);
bool rust_core_is_photo_selected(const AppCore *core, int32_t idx);
bool rust_core_is_folder_selected(const AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_is_folder_collapsed(const AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_cleared_banner_visible(const AppCore *core);
int32_t rust_core_cleared_selection_count(const AppCore *core);
bool rust_core_show_clear_banner_setting(const AppCore *core);
void rust_core_set_show_clear_banner_setting(AppCore *core, bool show);
bool rust_core_restore_cleared_selection(AppCore *core);
void rust_core_dismiss_cleared_banner(AppCore *core);

bool rust_core_is_zoom_explicit(const AppCore *core);
double rust_core_zoom_factor(const AppCore *core);
double rust_core_pan_norm_x(const AppCore *core);
double rust_core_pan_norm_y(const AppCore *core);
bool rust_core_show_pixel_grid(const AppCore *core);

int32_t rust_core_row_count(const AppCore *core);
bool rust_core_row_is_header(const AppCore *core, int32_t row);
bool rust_core_row_has_selection(const AppCore *core, int32_t row);
bool rust_core_row_section_info(
    const AppCore *core,
    int32_t row,
    WriteStrFn cb,
    void *heading_ctx,
    void *folder_path_ctx,
    void *folder_name_ctx,
    int32_t *out_direct_count,
    bool *out_is_root,
    int32_t *out_sec_index,
    size_t *out_child_dir_count,
    bool *out_is_collapsed
);
bool rust_core_row_child_dir_at(
    const AppCore *core,
    int32_t row,
    size_t child_idx,
    WriteStrFn cb,
    void *name_ctx,
    void *path_ctx
);
size_t rust_core_row_photo_count(const AppCore *core, int32_t row);
bool rust_core_row_photo_at(
    const AppCore *core,
    int32_t row,
    size_t col_idx,
    int32_t *out_global_idx,
    WriteStrFn cb,
    void *name_ctx,
    void *path_ctx,
    void *thumb_ctx,
    void *rel_ctx
);

int32_t rust_core_tree_row_count(const AppCore *core);
int32_t rust_core_tree_current_index(const AppCore *core);
bool rust_core_tree_row_info(
    const AppCore *core,
    int32_t row,
    WriteStrFn cb,
    void *name_ctx,
    void *path_ctx,
    void *rel_ctx,
    int32_t *out_depth,
    bool *out_has_children,
    bool *out_is_expanded,
    int32_t *out_photo_count,
    bool *out_in_main_pane
);
bool rust_core_tree_move_up(AppCore *core);
bool rust_core_tree_move_down(AppCore *core);
bool rust_core_tree_select_row(AppCore *core, int32_t row);
bool rust_core_tree_toggle_expand(AppCore *core, int32_t row);
bool rust_core_tree_expand_or_enter(AppCore *core);
bool rust_core_tree_collapse_or_parent(AppCore *core);
int32_t rust_core_tree_activate_row(AppCore *core, int32_t row, int32_t *out_scrolled_row);

void rust_core_collect_selected_paths(const AppCore *core, WriteStrFn cb, void *ctx);
void rust_core_collect_paste_candidates(const AppCore *core, WriteStrFn cb, void *ctx);
int32_t rust_core_paste_into_dir(
    AppCore *core,
    const uint8_t *const *src_ptrs,
    const size_t *src_lens,
    size_t src_count,
    const uint8_t *dest_ptr,
    size_t dest_len,
    bool is_cut,
    WriteStrFn cb,
    void *err_ctx
);

bool rust_core_select_photo(AppCore *core, int32_t idx);
bool rust_core_click_photo(AppCore *core, int32_t idx, int32_t mode);
bool rust_core_click_folder(AppCore *core, const uint8_t *ptr, size_t len, int32_t mode);
bool rust_core_toggle_photo_selection(AppCore *core, int32_t idx);
bool rust_core_toggle_folder_selection(AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_toggle_cursor_selection(AppCore *core);
bool rust_core_toggle_folder_collapsed(AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_toggle_collapse_selected_or_current(AppCore *core);
bool rust_core_open_photo_at(AppCore *core, int32_t idx);
bool rust_core_open_selected_photo(AppCore *core);
bool rust_core_close_viewer(AppCore *core);

bool rust_core_move_left_mode(AppCore *core, int32_t mode);
bool rust_core_move_right_mode(AppCore *core, int32_t mode);
bool rust_core_move_up_mode(AppCore *core, int32_t mode);
bool rust_core_move_down_mode(AppCore *core, int32_t mode);
bool rust_core_jump_rows_mode(AppCore *core, ptrdiff_t delta, int32_t mode);
bool rust_core_move_home_mode(AppCore *core, int32_t mode);
bool rust_core_move_end_mode(AppCore *core, int32_t mode);

bool rust_core_go_up_directory(AppCore *core);
bool rust_core_enter_subfolder(AppCore *core);
bool rust_core_open_directory(AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_go_back(AppCore *core);
bool rust_core_go_forward(AppCore *core);
void rust_core_refresh(AppCore *core);
void rust_core_toggle_recursive(AppCore *core);
void rust_core_toggle_empty_folders(AppCore *core);
void rust_core_set_search_query(AppCore *core, const uint8_t *ptr, size_t len);

bool rust_core_set_viewport_width(AppCore *core, int32_t width);
bool rust_core_set_cell_size(AppCore *core, int32_t size, int32_t vw);

void rust_core_reset_zoom_to_fit(AppCore *core);
void rust_core_set_explicit_zoom(AppCore *core, double factor);
void rust_core_step_zoom(AppCore *core, double cur_scale, double mult);
bool rust_core_set_pan_norm(AppCore *core, double nx, double ny);
void rust_core_toggle_pixel_grid(AppCore *core);
}

namespace {

void write_qstring(void *ctx, const uint8_t *ptr, size_t len) {
    auto *out = static_cast<QString *>(ctx);
    *out = QString::fromUtf8(reinterpret_cast<const char *>(ptr), static_cast<qsizetype>(len));
}

void append_qstringlist(void *ctx, const uint8_t *ptr, size_t len) {
    auto *list = static_cast<QStringList *>(ctx);
    list->append(QString::fromUtf8(reinterpret_cast<const char *>(ptr), static_cast<qsizetype>(len)));
}

QString decode_provider_id(const QString &rawId) {
    const qsizetype qpos = rawId.indexOf(QLatin1Char('?'));
    const QString clean = (qpos >= 0) ? rawId.left(qpos) : rawId;
    return QUrl::fromPercentEncoding(clean.toUtf8());
}

QImage make_fallback_tile(int dim = 64) {
    QImage img(dim, dim, QImage::Format_ARGB32);
    img.fill(QColor(45, 49, 58, 255));
    return img;
}

struct CoreGuard {
    AppCore *ptr = nullptr;
    explicit CoreGuard(AppCore *p) : ptr(p) {}
    ~CoreGuard() {
        if (ptr) {
            rust_core_destroy(ptr);
        }
    }
    CoreGuard(const CoreGuard &) = delete;
    CoreGuard &operator=(const CoreGuard &) = delete;
};

// ── Thread-Safe Nearest-Neighbor LRU Thumbnail Provider ──────────────────────

struct ThumbLruCache {
    using Key = QPair<QString, int>;
    using ListIt = std::list<std::pair<Key, QImage>>::iterator;

    QMutex mutex;
    size_t maxEntries = 640;
    std::list<std::pair<Key, QImage>> items;
    QHash<Key, ListIt> lookup;

    bool tryGet(const Key &key, QImage *out) {
        QMutexLocker lock(&mutex);
        auto it = lookup.find(key);
        if (it == lookup.end()) {
            return false;
        }
        items.splice(items.begin(), items, it.value());
        *out = it.value()->second;
        return true;
    }

    void insert(const Key &key, const QImage &img) {
        QMutexLocker lock(&mutex);
        auto it = lookup.find(key);
        if (it != lookup.end()) {
            it.value()->second = img;
            items.splice(items.begin(), items, it.value());
            return;
        }
        items.emplace_front(key, img);
        lookup.insert(key, items.begin());
        while (items.size() > maxEntries) {
            auto last = std::prev(items.end());
            lookup.remove(last->first);
            items.pop_back();
        }
    }

    void clear() {
        QMutexLocker lock(&mutex);
        lookup.clear();
        items.clear();
    }
};

class NearestThumbProvider : public QQuickImageProvider {
public:
    explicit NearestThumbProvider(std::shared_ptr<ThumbLruCache> cache)
        : QQuickImageProvider(
              QQuickImageProvider::Image,
              QQmlImageProviderBase::ForceAsynchronousImageLoading
          ),
          m_cache(std::move(cache)) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override {
        const QString filePath = decode_provider_id(id);
        int maxDim = 384;
        if (requestedSize.isValid()) {
            const int req = qMax(requestedSize.width(), requestedSize.height());
            if (req > 0 && req <= 256) {
                maxDim = 256;
            } else if (req > 256 && req <= 512) {
                maxDim = 512;
            } else if (req > 512) {
                maxDim = 768;
            }
        }

        QImage cached;
        if (m_cache->tryGet({filePath, maxDim}, &cached)) {
            if (size) {
                *size = cached.size();
            }
            return cached;
        }

        QImageReader reader(filePath);
        reader.setAutoTransform(true);
        QImage decoded = reader.read();
        if (decoded.isNull()) {
            decoded = make_fallback_tile(64);
        } else if (decoded.width() > maxDim || decoded.height() > maxDim) {
            decoded = decoded.scaled(
                maxDim,
                maxDim,
                Qt::KeepAspectRatio,
                Qt::FastTransformation
            );
        }

        m_cache->insert({filePath, maxDim}, decoded);
        if (size) {
            *size = decoded.size();
        }
        return decoded;
    }

private:
    std::shared_ptr<ThumbLruCache> m_cache;
};

// ── Exact 1:1 Native Full-Resolution Image Provider ──────────────────────────

class ExactFullProvider : public QQuickImageProvider {
public:
    explicit ExactFullProvider(std::shared_ptr<LastFullImageCache> shared)
        : QQuickImageProvider(QQuickImageProvider::Image),
          m_shared(std::move(shared)) {}

    QImage requestImage(const QString &id, QSize *size, const QSize & /*requestedSize*/) override {
        const QString filePath = decode_provider_id(id);
        QImageReader reader(filePath);
        reader.setAutoTransform(true);
        QImage img = reader.read();
        if (img.isNull()) {
            img = make_fallback_tile(64);
        }

        {
            QMutexLocker lock(&m_shared->mutex);
            m_shared->path = filePath;
            m_shared->image = img;
        }

        if (size) {
            *size = img.size();
        }
        return img;
    }

private:
    std::shared_ptr<LastFullImageCache> m_shared;
};

// ── Window-Level Keyboard Event Filter ───────────────────────────────────────

class WindowKeyFilter : public QObject {
public:
    WindowKeyFilter(QQuickWindow *win, BridgeController *ctrl, QObject *parent = nullptr)
        : QObject(parent), m_win(win), m_ctrl(ctrl) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched != m_win || event->type() != QEvent::KeyPress) {
            return false;
        }
        auto *ke = static_cast<QKeyEvent *>(event);
        const Qt::KeyboardModifiers mods = ke->modifiers();
        const bool alt = (mods & Qt::AltModifier) != 0;
        const bool ctrl = (mods & Qt::ControlModifier) != 0;
        const bool shift = (mods & Qt::ShiftModifier) != 0;
        const int key = ke->key();

        // Alt+F1: 3-state File Tree Sidebar toggle (Hidden->Show&Focus, Shown&Unfocused->Focus, Focused->Hide)
        if (alt && key == Qt::Key_F1) {
            m_ctrl->toggleFileTreeFocus();
            return true;
        }

        // Check if user is actively typing inside a text input (Path bar or SearchField)
        if (QQuickItem *focusItem = m_win->activeFocusItem()) {
            if (focusItem->inherits("QQuickTextInput") || focusItem->inherits("QQuickTextEdit")) {
                if (alt && key == Qt::Key_Up) {
                    m_ctrl->goUpDirectory();
                    return true;
                }
                return false;
            }
        }

        // Check if a modal dialog / drawer / context menu is open on rootWin
        if (m_win->property("modalOpen").toBool()) {
            return false;
        }

        // If the Left File Tree sidebar is focused, route navigation keys to the File Tree!
        if (m_ctrl->treeFocused()) {
            switch (key) {
            case Qt::Key_Up:
                m_ctrl->treeMoveUp();
                return true;
            case Qt::Key_Down:
                m_ctrl->treeMoveDown();
                return true;
            case Qt::Key_Right:
                m_ctrl->treeExpandOrEnter();
                return true;
            case Qt::Key_Left:
                m_ctrl->treeCollapseOrParent();
                return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Space:
                m_ctrl->treeActivateRow(m_ctrl->treeCurrentIndex());
                return true;
            case Qt::Key_Escape:
                m_ctrl->setTreeFocused(false);
                return true;
            default:
                break;
            }
        }

        // 1. Global directory, settings, and window shortcuts
        if (alt && key == Qt::Key_Up) {
            m_ctrl->goUpDirectory();
            return true;
        }
        if (alt && key == Qt::Key_Down) {
            m_ctrl->enterCurrentPhotoSubfolder();
            return true;
        }
        if (alt && key == Qt::Key_Left) {
            m_ctrl->goBack();
            return true;
        }
        if (alt && key == Qt::Key_Right) {
            m_ctrl->goForward();
            return true;
        }
        if (ctrl && key == Qt::Key_Comma) {
            m_ctrl->requestOpenSettings();
            return true;
        }
        if (ctrl && key == Qt::Key_O) {
            m_ctrl->requestOpenFolderDialog();
            return true;
        }
        if (ctrl && key == Qt::Key_L) {
            m_ctrl->requestFocusPathBar();
            return true;
        }
        if (ctrl && key == Qt::Key_F && m_ctrl->viewMode() == QStringLiteral("overview")) {
            m_ctrl->requestFocusSearchBar();
            return true;
        }
        if ((ctrl && key == Qt::Key_Q) || (!ctrl && !alt && key == Qt::Key_Q)) {
            QCoreApplication::quit();
            return true;
        }
        if (key == Qt::Key_F5) {
            m_ctrl->refresh();
            return true;
        }
        if (key == Qt::Key_F11) {
            if (m_win->visibility() == QWindow::FullScreen) {
                m_win->showNormal();
            } else {
                m_win->showFullScreen();
            }
            return true;
        }

        // 2. Overview mode shortcuts
        if (m_ctrl->viewMode() == QStringLiteral("overview")) {
            const int navMode = ctrl ? 1 : (shift ? 2 : 0);

            // Alt+' -> Toggle collapse/expand of current or selected folders
            if (alt && (key == Qt::Key_Apostrophe || key == Qt::Key_QuoteDbl)) {
                m_ctrl->toggleCollapseSelectedOrCurrent();
                return true;
            }
            // Ctrl+Shift+Z or Alt+Z -> Restore cleared multi-selection
            if ((ctrl && shift && key == Qt::Key_Z) || (alt && key == Qt::Key_Z)) {
                m_ctrl->restoreClearedSelection();
                return true;
            }
            // Ctrl+Space -> Toggle current cursor item in/out of selection
            if (ctrl && key == Qt::Key_Space) {
                m_ctrl->toggleCursorSelection();
                return true;
            }
            // Clipboard file operations
            if (ctrl && shift && key == Qt::Key_C) {
                m_ctrl->copyImage();
                return true;
            }
            if (ctrl && alt && key == Qt::Key_C) {
                m_ctrl->copyFileLocation();
                return true;
            }
            if (ctrl && !shift && !alt && key == Qt::Key_C) {
                m_ctrl->copySelectedFiles();
                return true;
            }
            if (ctrl && !shift && !alt && key == Qt::Key_X) {
                m_ctrl->cutSelectedFiles();
                return true;
            }
            if (ctrl && !shift && !alt && key == Qt::Key_V) {
                m_ctrl->pasteFiles();
                return true;
            }

            switch (key) {
            case Qt::Key_Left:
                m_ctrl->moveLeft(navMode);
                return true;
            case Qt::Key_Right:
                m_ctrl->moveRight(navMode);
                return true;
            case Qt::Key_Up:
                m_ctrl->moveUp(navMode);
                return true;
            case Qt::Key_Down:
                m_ctrl->moveDown(navMode);
                return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Space:
                if (ctrl) {
                    m_ctrl->enterCurrentPhotoSubfolder();
                } else {
                    m_ctrl->openSelectedPhoto();
                }
                return true;
            case Qt::Key_PageUp:
                m_ctrl->movePageUp(navMode);
                return true;
            case Qt::Key_PageDown:
                m_ctrl->movePageDown(navMode);
                return true;
            case Qt::Key_Home:
                m_ctrl->moveHome(navMode);
                return true;
            case Qt::Key_End:
                m_ctrl->moveEnd(navMode);
                return true;
            case Qt::Key_R:
                m_ctrl->toggleRecursive();
                return true;
            case Qt::Key_E:
                m_ctrl->toggleShowEmptyFolders();
                return true;
            case Qt::Key_Plus:
            case Qt::Key_Equal:
                m_ctrl->requestAdjustCellSize(24);
                return true;
            case Qt::Key_Minus:
            case Qt::Key_Underscore:
                m_ctrl->requestAdjustCellSize(-24);
                return true;
            default:
                return false;
            }
        }

        // 3. Single-Photo Viewer mode shortcuts
        if (m_ctrl->viewMode() == QStringLiteral("viewer")) {
            if (ctrl && alt && key == Qt::Key_C) {
                m_ctrl->copyFileLocation();
                return true;
            }
            if (ctrl && shift && key == Qt::Key_C) {
                m_ctrl->copyImage();
                return true;
            }
            if (ctrl && !shift && !alt && key == Qt::Key_C) {
                m_ctrl->copyImage();
                return true;
            }
            if (ctrl && !shift && !alt && key == Qt::Key_X) {
                m_ctrl->cutSelectedFiles();
                return true;
            }
            if (ctrl && !shift && !alt && key == Qt::Key_V) {
                m_ctrl->pasteFiles();
                return true;
            }

            switch (key) {
            case Qt::Key_Left:
                if (shift) {
                    m_ctrl->requestViewerPan(64, 0);
                } else {
                    m_ctrl->moveLeft(0);
                }
                return true;
            case Qt::Key_Right:
                if (shift) {
                    m_ctrl->requestViewerPan(-64, 0);
                } else {
                    m_ctrl->moveRight(0);
                }
                return true;
            case Qt::Key_Up:
            case Qt::Key_W:
            case Qt::Key_K:
                m_ctrl->requestViewerPan(0, 64);
                return true;
            case Qt::Key_Down:
            case Qt::Key_S:
            case Qt::Key_J:
                m_ctrl->requestViewerPan(0, -64);
                return true;
            case Qt::Key_A:
            case Qt::Key_H:
                m_ctrl->requestViewerPan(64, 0);
                return true;
            case Qt::Key_D:
            case Qt::Key_L:
                m_ctrl->requestViewerPan(-64, 0);
                return true;
            case Qt::Key_Escape:
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Backspace:
                m_ctrl->closeViewer();
                return true;
            case Qt::Key_Plus:
            case Qt::Key_Equal:
                m_ctrl->requestViewerZoomMultiplier(1.25);
                return true;
            case Qt::Key_Minus:
            case Qt::Key_Underscore:
                m_ctrl->requestViewerZoomMultiplier(1.0 / 1.25);
                return true;
            case Qt::Key_0:
            case Qt::Key_F:
                m_ctrl->resetZoomToFit();
                return true;
            case Qt::Key_1:
                m_ctrl->setExplicitZoom(1.0);
                return true;
            case Qt::Key_2:
                m_ctrl->setExplicitZoom(2.0);
                return true;
            case Qt::Key_3:
                m_ctrl->setExplicitZoom(3.0);
                return true;
            case Qt::Key_4:
                m_ctrl->setExplicitZoom(4.0);
                return true;
            case Qt::Key_8:
                m_ctrl->setExplicitZoom(8.0);
                return true;
            case Qt::Key_9:
                m_ctrl->setExplicitZoom(16.0);
                return true;
            case Qt::Key_G:
                m_ctrl->togglePixelGrid();
                return true;
            case Qt::Key_Home:
                m_ctrl->moveHome(0);
                return true;
            case Qt::Key_End:
                m_ctrl->moveEnd(0);
                return true;
            default:
                return false;
            }
        }

        return false;
    }

private:
    QQuickWindow *m_win;
    BridgeController *m_ctrl;
};

} // namespace

// ── OverviewRowModel Implementation ──────────────────────────────────────────

OverviewRowModel::OverviewRowModel(AppCore *core, QObject *parent)
    : QAbstractListModel(parent), m_core(core) {}

int OverviewRowModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return rust_core_row_count(m_core);
}

QHash<int, QByteArray> OverviewRowModel::roleNames() const {
    return {
        {RowTypeRole, QByteArrayLiteral("rowType")},
        {HeadingRole, QByteArrayLiteral("heading")},
        {FolderPathRole, QByteArrayLiteral("folderPath")},
        {FolderNameRole, QByteArrayLiteral("folderName")},
        {DirectCountRole, QByteArrayLiteral("directCount")},
        {IsRootRole, QByteArrayLiteral("isRoot")},
        {ChildDirsRole, QByteArrayLiteral("childDirs")},
        {PhotosRole, QByteArrayLiteral("photos")},
        {SectionIndexRole, QByteArrayLiteral("sectionIndex")},
        {IsCollapsedRole, QByteArrayLiteral("isCollapsed")},
    };
}

QVariant OverviewRowModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const int row = index.row();
    if (row < 0 || row >= rust_core_row_count(m_core)) {
        return {};
    }

    const bool isHeader = rust_core_row_is_header(m_core, row);
    if (role == RowTypeRole) {
        return isHeader ? QStringLiteral("header") : QStringLiteral("photos");
    }

    QString heading, folderPath, folderName;
    int32_t directCount = 0;
    bool isRoot = false;
    int32_t secIndex = 0;
    size_t childDirCount = 0;
    bool isCollapsed = false;
    if (!rust_core_row_section_info(
            m_core,
            row,
            &write_qstring,
            &heading,
            &folderPath,
            &folderName,
            &directCount,
            &isRoot,
            &secIndex,
            &childDirCount,
            &isCollapsed
        )) {
        return {};
    }

    switch (role) {
    case HeadingRole:
        return heading;
    case FolderPathRole:
        return folderPath;
    case FolderNameRole:
        return folderName;
    case DirectCountRole:
        return directCount;
    case IsRootRole:
        return isRoot;
    case SectionIndexRole:
        return secIndex;
    case IsCollapsedRole:
        return isCollapsed;
    case ChildDirsRole: {
        QVariantList list;
        if (isHeader) {
            list.reserve(static_cast<qsizetype>(childDirCount));
            for (size_t i = 0; i < childDirCount; ++i) {
                QString cname, cpath;
                if (rust_core_row_child_dir_at(m_core, row, i, &write_qstring, &cname, &cpath)) {
                    QVariantMap item;
                    item.insert(QStringLiteral("name"), cname);
                    item.insert(QStringLiteral("path"), cpath);
                    list.append(item);
                }
            }
        }
        return list;
    }
    case PhotosRole: {
        QVariantList list;
        if (!isHeader) {
            const size_t n = rust_core_row_photo_count(m_core, row);
            list.reserve(static_cast<qsizetype>(n));
            for (size_t c = 0; c < n; ++c) {
                int32_t gidx = 0;
                QString pname, ppath, pthumb, prel;
                if (rust_core_row_photo_at(
                        m_core, row, c, &gidx, &write_qstring, &pname, &ppath, &pthumb, &prel
                    )) {
                    QVariantMap item;
                    item.insert(QStringLiteral("globalIndex"), gidx);
                    item.insert(QStringLiteral("fileName"), pname);
                    item.insert(QStringLiteral("filePath"), ppath);
                    item.insert(QStringLiteral("thumbUrl"), pthumb);
                    item.insert(QStringLiteral("relFolder"), prel);
                    list.append(item);
                }
            }
        }
        return list;
    }
    default:
        return {};
    }
}

void OverviewRowModel::beginFullReset() {
    beginResetModel();
}

void OverviewRowModel::endFullReset() {
    endResetModel();
}

// ── FolderTreeModel Implementation ───────────────────────────────────────────

FolderTreeModel::FolderTreeModel(AppCore *core, QObject *parent)
    : QAbstractListModel(parent), m_core(core) {}

int FolderTreeModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return rust_core_tree_row_count(m_core);
}

QHash<int, QByteArray> FolderTreeModel::roleNames() const {
    return {
        {NameRole, QByteArrayLiteral("name")},
        {PathRole, QByteArrayLiteral("path")},
        {RelPathRole, QByteArrayLiteral("relPath")},
        {DepthRole, QByteArrayLiteral("depth")},
        {HasChildrenRole, QByteArrayLiteral("hasChildren")},
        {IsExpandedRole, QByteArrayLiteral("isExpanded")},
        {PhotoCountRole, QByteArrayLiteral("photoCount")},
        {InMainPaneRole, QByteArrayLiteral("inMainPane")},
    };
}

QVariant FolderTreeModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const int row = index.row();
    if (row < 0 || row >= rust_core_tree_row_count(m_core)) {
        return {};
    }
    QString name, path, relPath;
    int32_t depth = 0;
    bool hasChildren = false;
    bool isExpanded = false;
    int32_t photoCount = 0;
    bool inMainPane = false;
    if (!rust_core_tree_row_info(
            m_core,
            row,
            &write_qstring,
            &name,
            &path,
            &relPath,
            &depth,
            &hasChildren,
            &isExpanded,
            &photoCount,
            &inMainPane
        )) {
        return {};
    }

    switch (role) {
    case NameRole:
        return name;
    case PathRole:
        return path;
    case RelPathRole:
        return relPath;
    case DepthRole:
        return depth;
    case HasChildrenRole:
        return hasChildren;
    case IsExpandedRole:
        return isExpanded;
    case PhotoCountRole:
        return photoCount;
    case InMainPaneRole:
        return inMainPane;
    default:
        return {};
    }
}

void FolderTreeModel::beginFullReset() {
    beginResetModel();
}

void FolderTreeModel::endFullReset() {
    endResetModel();
}

// ── BridgeController Implementation ──────────────────────────────────────────

BridgeController::BridgeController(
    AppCore *core,
    std::shared_ptr<LastFullImageCache> fullCache,
    std::function<void()> clearThumbsFn,
    QObject *parent
)
    : QObject(parent),
      m_core(core),
      m_rowModel(new OverviewRowModel(core, this)),
      m_treeModel(new FolderTreeModel(core, this)),
      m_fullCache(std::move(fullCache)),
      m_clearThumbsFn(std::move(clearThumbsFn)) {
    // Load persisted user preferences from QSettings
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    const bool showBanner = settings.value(QStringLiteral("showClearSelectionBanner"), true).toBool();
    rust_core_set_show_clear_banner_setting(m_core, showBanner);

    if (QClipboard *cb = QGuiApplication::clipboard()) {
        connect(cb, &QClipboard::dataChanged, this, &BridgeController::clipboardChanged);
    }

    syncCurrentPhotoCache(false);
}

QString BridgeController::rootPath() const {
    QString out;
    rust_core_root_path(m_core, &write_qstring, &out);
    return out;
}

QString BridgeController::rootName() const {
    QString out;
    rust_core_root_name(m_core, &write_qstring, &out);
    return out;
}

QString BridgeController::searchQuery() const {
    QString out;
    rust_core_search_query(m_core, &write_qstring, &out);
    return out;
}

bool BridgeController::canGoUp() const {
    return rust_core_can_go_up(m_core);
}

bool BridgeController::canGoBack() const {
    return rust_core_can_go_back(m_core);
}

bool BridgeController::canGoForward() const {
    return rust_core_can_go_forward(m_core);
}

QVariantList BridgeController::breadcrumbs() const {
    QVariantList list;
    const size_t n = rust_core_breadcrumbs_count(m_core);
    list.reserve(static_cast<qsizetype>(n));
    for (size_t i = 0; i < n; ++i) {
        QString label, path;
        rust_core_breadcrumb_at(m_core, i, &write_qstring, &label, &path);
        QVariantMap m;
        m.insert(QStringLiteral("label"), label);
        m.insert(QStringLiteral("path"), path);
        list.append(m);
    }
    return list;
}

QString BridgeController::viewMode() const {
    return rust_core_is_viewer_mode(m_core) ? QStringLiteral("viewer") : QStringLiteral("overview");
}

bool BridgeController::recursive() const {
    return rust_core_recursive(m_core);
}

bool BridgeController::showEmptyFolders() const {
    return rust_core_show_empty_folders(m_core);
}

int BridgeController::totalPhotos() const {
    return rust_core_total_photos(m_core);
}

int BridgeController::totalSections() const {
    return rust_core_total_sections(m_core);
}

int BridgeController::cellSize() const {
    return rust_core_cell_size(m_core);
}

int BridgeController::columns() const {
    return rust_core_columns(m_core);
}

int BridgeController::cursorPhotoIndex() const {
    return rust_core_cursor_photo_index(m_core);
}

QString BridgeController::cursorFolderPath() const {
    QString out;
    rust_core_cursor_folder_path(m_core, &write_qstring, &out);
    return out;
}

int BridgeController::selectedCount() const {
    return rust_core_selected_count(m_core);
}

bool BridgeController::clearedBannerVisible() const {
    return rust_core_cleared_banner_visible(m_core);
}

int BridgeController::clearedSelectionCount() const {
    return rust_core_cleared_selection_count(m_core);
}

bool BridgeController::showClearSelectionBanner() const {
    return rust_core_show_clear_banner_setting(m_core);
}

int BridgeController::treeCurrentIndex() const {
    return rust_core_tree_current_index(m_core);
}

bool BridgeController::hasClipboardFiles() const {
    QStringList paths;
    bool isCut = false;
    return readClipboardFiles(&paths, &isCut) && !paths.isEmpty();
}

QString BridgeController::zoomMode() const {
    return rust_core_is_zoom_explicit(m_core) ? QStringLiteral("explicit") : QStringLiteral("fit");
}

double BridgeController::zoomFactor() const {
    return rust_core_zoom_factor(m_core);
}

int BridgeController::zoomPercent() const {
    return static_cast<int>(std::lround(rust_core_zoom_factor(m_core) * 100.0));
}

double BridgeController::panNormX() const {
    return rust_core_pan_norm_x(m_core);
}

double BridgeController::panNormY() const {
    return rust_core_pan_norm_y(m_core);
}

bool BridgeController::showPixelGrid() const {
    return rust_core_show_pixel_grid(m_core);
}

bool BridgeController::isPhotoSelected(int idx) const {
    return rust_core_is_photo_selected(m_core, idx);
}

bool BridgeController::isFolderSelected(const QString &folderPath) const {
    const QByteArray utf8 = folderPath.toUtf8();
    return rust_core_is_folder_selected(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
}

bool BridgeController::isFolderCollapsed(const QString &folderPath) const {
    const QByteArray utf8 = folderPath.toUtf8();
    return rust_core_is_folder_collapsed(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
}

void BridgeController::bumpSelectionAndMinimap() {
    ++m_selectionRevision;
    ++m_minimapRevision;
    emit selectionChanged();
    emit minimapChanged();
}

void BridgeController::syncCurrentPhotoCache(bool emitScroll) {
    m_cachedIndex = rust_core_current_index(m_core);
    m_curName.clear();
    m_curPath.clear();
    m_curRel.clear();
    m_curFolder.clear();
    m_curFullUrl.clear();
    m_curSizeText.clear();
    m_curImgWidth = 0;
    m_curImgHeight = 0;

    if (m_cachedIndex >= 0) {
        rust_core_current_photo_info(
            m_core,
            &write_qstring,
            &m_curName,
            &m_curPath,
            &m_curRel,
            &m_curFolder,
            &m_curFullUrl,
            &m_curSizeText
        );

        QImageReader reader(m_curPath);
        reader.setAutoTransform(true);
        const QSize sz = reader.size();
        if (sz.isValid()) {
            const auto tr = reader.transformation();
            const bool rot90 = (tr & QImageIOHandler::TransformationRotate90)
                || (tr & QImageIOHandler::TransformationRotate270);
            m_curImgWidth = rot90 ? sz.height() : sz.width();
            m_curImgHeight = rot90 ? sz.width() : sz.height();
        }
    }

    emit currentIndexChanged();
    bumpSelectionAndMinimap();

    if (emitScroll) {
        int32_t listRow = 0;
        int32_t headerRow = 0;
        if (rust_core_current_grid_rows(m_core, &listRow, &headerRow)) {
            emit ensureVisibleRequested(listRow, headerRow);
        }
    }
}

// ── Selection & Collapse Slots ───────────────────────────────────────────────

void BridgeController::selectPhoto(int index) {
    rust_core_select_photo(m_core, index);
    syncCurrentPhotoCache(true);
}

void BridgeController::clickPhoto(int index, int mode) {
    if (rust_core_click_photo(m_core, index, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::clickFolder(const QString &folderPath, int mode) {
    const QByteArray utf8 = folderPath.toUtf8();
    if (rust_core_click_folder(
            m_core,
            reinterpret_cast<const uint8_t *>(utf8.constData()),
            static_cast<size_t>(utf8.size()),
            mode
        )) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::togglePhotoSelection(int index) {
    if (rust_core_toggle_photo_selection(m_core, index)) {
        syncCurrentPhotoCache(false);
    }
}

void BridgeController::toggleFolderSelection(const QString &folderPath) {
    const QByteArray utf8 = folderPath.toUtf8();
    if (rust_core_toggle_folder_selection(
            m_core,
            reinterpret_cast<const uint8_t *>(utf8.constData()),
            static_cast<size_t>(utf8.size())
        )) {
        syncCurrentPhotoCache(false);
    }
}

void BridgeController::toggleCursorSelection() {
    if (rust_core_toggle_cursor_selection(m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::toggleFolderCollapsed(const QString &folderPath) {
    const QByteArray utf8 = folderPath.toUtf8();
    m_rowModel->beginFullReset();
    const bool ok = rust_core_toggle_folder_collapsed(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_rowModel->endFullReset();
    if (ok) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::toggleCollapseSelectedOrCurrent() {
    m_rowModel->beginFullReset();
    const bool ok = rust_core_toggle_collapse_selected_or_current(m_core);
    m_rowModel->endFullReset();
    if (ok) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::restoreClearedSelection() {
    if (rust_core_restore_cleared_selection(m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::dismissClearedBanner() {
    rust_core_dismiss_cleared_banner(m_core);
    bumpSelectionAndMinimap();
}

void BridgeController::setShowClearSelectionBanner(bool show) {
    rust_core_set_show_clear_banner_setting(m_core, show);
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    settings.setValue(QStringLiteral("showClearSelectionBanner"), show);
    emit settingsChanged();
    bumpSelectionAndMinimap();
}

QVariantList BridgeController::minimapRows() const {
    const int n = rust_core_row_count(m_core);
    QVariantList out;
    out.reserve(n);

    int32_t curListRow = -1;
    int32_t curHdrRow = -1;
    rust_core_current_grid_rows(m_core, &curListRow, &curHdrRow);

    for (int r = 0; r < n; ++r) {
        const bool isHdr = rust_core_row_is_header(m_core, r);
        QString heading, folderPath, folderName;
        int32_t directCount = 0;
        bool isRoot = false;
        int32_t secIdx = 0;
        size_t childDirCount = 0;
        bool isCollapsed = false;
        rust_core_row_section_info(
            m_core,
            r,
            &write_qstring,
            &heading,
            &folderPath,
            &folderName,
            &directCount,
            &isRoot,
            &secIdx,
            &childDirCount,
            &isCollapsed
        );

        QVariantMap m;
        m.insert(QStringLiteral("isHeader"), isHdr);
        m.insert(QStringLiteral("heading"), heading);
        m.insert(QStringLiteral("directCount"), directCount);
        m.insert(QStringLiteral("sectionIndex"), secIdx);
        m.insert(QStringLiteral("isCollapsed"), isCollapsed);
        m.insert(QStringLiteral("photoCount"), isHdr ? 0 : static_cast<int>(rust_core_row_photo_count(m_core, r)));
        m.insert(QStringLiteral("hasSelection"), rust_core_row_has_selection(m_core, r));
        m.insert(QStringLiteral("isCursor"), r == curListRow);
        out.append(m);
    }
    return out;
}

// ── Expandable Left File Tree (Alt+F1 3-State Machine) ───────────────────────

void BridgeController::setTreeVisible(bool visible) {
    if (m_treeVisible == visible && (visible || !m_treeFocused)) {
        return;
    }
    m_treeVisible = visible;
    if (!visible) {
        m_treeFocused = false;
    }
    emit treeStateChanged();
}

void BridgeController::setTreeFocused(bool focused) {
    if (focused && !m_treeVisible) {
        m_treeVisible = true;
    }
    if (m_treeFocused != focused) {
        m_treeFocused = focused;
        emit treeStateChanged();
    }
}

void BridgeController::toggleFileTreeFocus() {
    // 3-state machine:
    //   1. Hidden             -> Shows AND focuses
    //   2. Shown & Unfocused  -> Focuses
    //   3. Shown & Focused    -> Hides (and unfocuses)
    if (!m_treeVisible) {
        m_treeVisible = true;
        m_treeFocused = true;
    } else if (!m_treeFocused) {
        m_treeFocused = true;
    } else {
        m_treeFocused = false;
        m_treeVisible = false;
    }
    emit treeStateChanged();
}

void BridgeController::treeMoveUp() {
    if (rust_core_tree_move_up(m_core)) {
        emit treeStateChanged();
    }
}

void BridgeController::treeMoveDown() {
    if (rust_core_tree_move_down(m_core)) {
        emit treeStateChanged();
    }
}

void BridgeController::treeExpandOrEnter() {
    m_treeModel->beginFullReset();
    const bool ok = rust_core_tree_expand_or_enter(m_core);
    m_treeModel->endFullReset();
    if (ok) {
        emit treeStateChanged();
    }
}

void BridgeController::treeCollapseOrParent() {
    m_treeModel->beginFullReset();
    const bool ok = rust_core_tree_collapse_or_parent(m_core);
    m_treeModel->endFullReset();
    if (ok) {
        emit treeStateChanged();
    }
}

void BridgeController::treeSelectRow(int row) {
    if (rust_core_tree_select_row(m_core, row)) {
        emit treeStateChanged();
    }
}

void BridgeController::treeToggleExpand(int row) {
    m_treeModel->beginFullReset();
    const bool ok = rust_core_tree_toggle_expand(m_core, row);
    m_treeModel->endFullReset();
    if (ok) {
        emit treeStateChanged();
    }
}

void BridgeController::treeActivateRow(int row) {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    int32_t scrolledRow = -1;

    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const int32_t res = rust_core_tree_activate_row(m_core, row, &scrolledRow);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();

    if (res == 1) {
        // Scrolled to existing section in main pane
        if (wasViewer) {
            emit viewModeChanged();
        }
        syncCurrentPhotoCache(false);
        emit scrollToRowAtTopRequested(scrolledRow);
        emit treeStateChanged();
    } else if (res == 2) {
        // Folder wasn't visible in main pane -> opened as new root!
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        syncCurrentPhotoCache(true);
        emit treeStateChanged();
    }
}

// ── Clipboard & File Operations (Copy Image, Copy Location, Copy, Cut, Paste)

void BridgeController::copyImage() {
    if (!m_curPath.isEmpty()) {
        copyImageAt(m_curPath);
    }
}

void BridgeController::copyImageAt(const QString &filePath) {
    if (filePath.isEmpty()) {
        return;
    }
    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    const QImage img = reader.read();
    if (img.isNull()) {
        emit statusToastRequested(QStringLiteral("Could not decode image to copy"));
        return;
    }
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        cb->setImage(img);
        emit statusToastRequested(
            QStringLiteral("Copied image: %1").arg(QFileInfo(filePath).fileName())
        );
    }
}

void BridgeController::copyFileLocation() {
    QStringList paths;
    rust_core_collect_selected_paths(m_core, &append_qstringlist, &paths);
    if (paths.isEmpty() && !m_curPath.isEmpty()) {
        paths.append(m_curPath);
    }
    if (paths.isEmpty()) {
        return;
    }
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        cb->setText(paths.join(QLatin1Char('\n')));
        emit statusToastRequested(
            paths.size() == 1
                ? QStringLiteral("Copied path: %1").arg(paths.first())
                : QStringLiteral("Copied %1 file paths").arg(paths.size())
        );
    }
}

void BridgeController::copyFileLocationFor(const QString &filePath) {
    if (filePath.isEmpty()) {
        return;
    }
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        cb->setText(filePath);
        emit statusToastRequested(QStringLiteral("Copied path: %1").arg(filePath));
    }
}

void BridgeController::putPathsOnClipboard(const QStringList &paths, bool isCut) {
    if (paths.isEmpty()) {
        return;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        return;
    }
    auto *mime = new QMimeData();
    QList<QUrl> urls;
    QStringList gnomeLines;
    gnomeLines.append(isCut ? QStringLiteral("cut") : QStringLiteral("copy"));
    urls.reserve(paths.size());
    for (const QString &p : paths) {
        const QUrl u = QUrl::fromLocalFile(p);
        urls.append(u);
        gnomeLines.append(u.toString(QUrl::FullyEncoded));
    }
    mime->setUrls(urls);
    mime->setText(paths.join(QLatin1Char('\n')));
    // KDE Dolphin standard cut marker
    mime->setData(QStringLiteral("application/x-kde-cutselection"), isCut ? QByteArray("1") : QByteArray("0"));
    // FreeDesktop / GTK / Nautilus compatible marker
    mime->setData(QStringLiteral("x-special/gnome-copied-files"), gnomeLines.join(QLatin1Char('\n')).toUtf8());
    cb->setMimeData(mime);
    emit clipboardChanged();

    const QString verb = isCut ? QStringLiteral("Cut") : QStringLiteral("Copied");
    emit statusToastRequested(
        paths.size() == 1
            ? QStringLiteral("%1: %2").arg(verb, QFileInfo(paths.first()).fileName())
            : QStringLiteral("%1 %2 items").arg(verb).arg(paths.size())
    );
}

void BridgeController::copySelectedFiles() {
    QStringList paths;
    rust_core_collect_selected_paths(m_core, &append_qstringlist, &paths);
    putPathsOnClipboard(paths, false);
}

void BridgeController::copySinglePath(const QString &filePath) {
    if (!filePath.isEmpty()) {
        putPathsOnClipboard({filePath}, false);
    }
}

void BridgeController::cutSelectedFiles() {
    QStringList paths;
    rust_core_collect_selected_paths(m_core, &append_qstringlist, &paths);
    putPathsOnClipboard(paths, true);
}

void BridgeController::cutSinglePath(const QString &filePath) {
    if (!filePath.isEmpty()) {
        putPathsOnClipboard({filePath}, true);
    }
}

bool BridgeController::readClipboardFiles(QStringList *outPaths, bool *outIsCut) const {
    const QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        return false;
    }
    const QMimeData *mime = cb->mimeData();
    if (!mime) {
        return false;
    }
    bool isCut = false;
    if (mime->hasFormat(QStringLiteral("application/x-kde-cutselection"))) {
        isCut = (mime->data(QStringLiteral("application/x-kde-cutselection")).trimmed() == "1");
    } else if (mime->hasFormat(QStringLiteral("x-special/gnome-copied-files"))) {
        const QByteArray raw = mime->data(QStringLiteral("x-special/gnome-copied-files"));
        isCut = raw.startsWith("cut\n");
    }

    QStringList paths;
    if (mime->hasUrls()) {
        for (const QUrl &u : mime->urls()) {
            if (u.isLocalFile()) {
                const QString lp = u.toLocalFile();
                if (!lp.isEmpty() && QFileInfo::exists(lp)) {
                    paths.append(lp);
                }
            }
        }
    }
    if (outPaths) *outPaths = paths;
    if (outIsCut) *outIsCut = isCut;
    return !paths.isEmpty();
}

void BridgeController::pasteFiles() {
    QStringList srcPaths;
    bool isCut = false;
    if (!readClipboardFiles(&srcPaths, &isCut)) {
        emit statusToastRequested(QStringLiteral("Clipboard has no local files to paste"));
        return;
    }

    QStringList candidates;
    rust_core_collect_paste_candidates(m_core, &append_qstringlist, &candidates);
    if (candidates.isEmpty()) {
        candidates.append(rootPath());
    }

    if (candidates.size() > 1) {
        emit pasteDestinationPromptRequested(candidates, isCut, static_cast<int>(srcPaths.size()));
        return;
    }

    executePasteToTargets(srcPaths, {candidates.first()}, isCut);
}

void BridgeController::pasteFilesInto(const QString &destDir) {
    QStringList srcPaths;
    bool isCut = false;
    if (!readClipboardFiles(&srcPaths, &isCut)) {
        emit statusToastRequested(QStringLiteral("Clipboard has no local files to paste"));
        return;
    }
    executePasteToTargets(srcPaths, {destDir}, isCut);
}

void BridgeController::pasteFilesIntoAll(const QStringList &destDirs) {
    QStringList srcPaths;
    bool isCut = false;
    if (!readClipboardFiles(&srcPaths, &isCut)) {
        emit statusToastRequested(QStringLiteral("Clipboard has no local files to paste"));
        return;
    }
    // For multi-destination paste, always copy (moving to multiple destinations is ambiguous)
    executePasteToTargets(srcPaths, destDirs, false);
}

void BridgeController::executePasteToTargets(
    const QStringList &srcPaths,
    const QStringList &destDirs,
    bool isCut
) {
    if (srcPaths.isEmpty() || destDirs.isEmpty()) {
        return;
    }

    std::vector<QByteArray> srcUtf8;
    std::vector<const uint8_t *> srcPtrs;
    std::vector<size_t> srcLens;
    srcUtf8.reserve(static_cast<size_t>(srcPaths.size()));
    srcPtrs.reserve(static_cast<size_t>(srcPaths.size()));
    srcLens.reserve(static_cast<size_t>(srcPaths.size()));
    for (const QString &s : srcPaths) {
        srcUtf8.push_back(s.toUtf8());
        srcPtrs.push_back(reinterpret_cast<const uint8_t *>(srcUtf8.back().constData()));
        srcLens.push_back(static_cast<size_t>(srcUtf8.back().size()));
    }

    int totalPasted = 0;
    QString lastErr;

    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    for (const QString &dest : destDirs) {
        const QByteArray destUtf8 = dest.toUtf8();
        QString err;
        const int32_t res = rust_core_paste_into_dir(
            m_core,
            srcPtrs.data(),
            srcLens.data(),
            srcPtrs.size(),
            reinterpret_cast<const uint8_t *>(destUtf8.constData()),
            static_cast<size_t>(destUtf8.size()),
            isCut,
            &write_qstring,
            &err
        );
        if (res < 0) {
            lastErr = err;
        } else {
            totalPasted += res;
        }
    }
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();

    if (m_clearThumbsFn && totalPasted > 0) {
        m_clearThumbsFn();
    }
    if (isCut && totalPasted > 0) {
        if (QClipboard *cb = QGuiApplication::clipboard()) {
            cb->clear();
        }
        emit clipboardChanged();
    }

    emit statsChanged();
    emit treeStateChanged();
    syncCurrentPhotoCache(false);

    if (!lastErr.isEmpty()) {
        emit statusToastRequested(lastErr);
    } else if (totalPasted > 0) {
        const QString verb = isCut ? QStringLiteral("Moved") : QStringLiteral("Pasted");
        const QString destLabel = (destDirs.size() == 1)
            ? QFileInfo(destDirs.first()).fileName()
            : QStringLiteral("%1 folders").arg(destDirs.size());
        emit statusToastRequested(
            QStringLiteral("%1 %2 item%3 into %4")
                .arg(verb)
                .arg(totalPasted)
                .arg(totalPasted == 1 ? QString() : QStringLiteral("s"))
                .arg(destLabel)
        );
    }
}

// ── Navigation & View Mode Slots ─────────────────────────────────────────────

void BridgeController::openPhotoAt(int index) {
    const bool modeChanged = rust_core_open_photo_at(m_core, index);
    syncCurrentPhotoCache(true);
    if (modeChanged) {
        emit viewModeChanged();
    }
}

void BridgeController::openSelectedPhoto() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    const QString prevRoot = rootPath();
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const bool changed = rust_core_open_selected_photo(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();

    if (changed) {
        if (rust_core_is_viewer_mode(m_core) != wasViewer) {
            emit viewModeChanged();
        }
        if (rootPath() != prevRoot) {
            emit rootPathChanged();
            emit statsChanged();
            emit treeStateChanged();
        }
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::closeViewer() {
    if (rust_core_close_viewer(m_core)) {
        emit viewModeChanged();
        int32_t listRow = 0;
        int32_t headerRow = 0;
        if (rust_core_current_grid_rows(m_core, &listRow, &headerRow)) {
            emit ensureVisibleRequested(listRow, headerRow);
        }
    }
}

void BridgeController::toggleViewMode() {
    if (rust_core_is_viewer_mode(m_core)) {
        closeViewer();
    } else {
        openSelectedPhoto();
    }
}

void BridgeController::moveLeft(int mode) {
    if (rust_core_move_left_mode(m_core, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveRight(int mode) {
    if (rust_core_move_right_mode(m_core, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveUp(int mode) {
    if (rust_core_move_up_mode(m_core, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveDown(int mode) {
    if (rust_core_move_down_mode(m_core, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::movePageUp(int mode) {
    if (rust_core_jump_rows_mode(m_core, -5, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::movePageDown(int mode) {
    if (rust_core_jump_rows_mode(m_core, 5, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveHome(int mode) {
    if (rust_core_move_home_mode(m_core, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveEnd(int mode) {
    if (rust_core_move_end_mode(m_core, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goUpDirectory() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const bool ok = rust_core_go_up_directory(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        emit treeStateChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::enterCurrentPhotoSubfolder() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const bool ok = rust_core_enter_subfolder(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        emit treeStateChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::openDirectory(const QString &pathOrUrl) {
    if (pathOrUrl.isEmpty()) {
        return;
    }
    QString local = pathOrUrl;
    if (pathOrUrl.startsWith(QStringLiteral("file://"))) {
        local = QUrl(pathOrUrl).toLocalFile();
    }
    if (local.isEmpty()) {
        return;
    }
    const QByteArray utf8 = local.toUtf8();
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const bool ok = rust_core_open_directory(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        emit treeStateChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goBack() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const bool ok = rust_core_go_back(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        emit treeStateChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goForward() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    const bool ok = rust_core_go_forward(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        emit treeStateChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::refresh() {
    if (m_clearThumbsFn) {
        m_clearThumbsFn();
    }
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    rust_core_refresh(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    emit statsChanged();
    emit treeStateChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::toggleRecursive() {
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    rust_core_toggle_recursive(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    emit statsChanged();
    emit treeStateChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::toggleShowEmptyFolders() {
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    rust_core_toggle_empty_folders(m_core);
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    emit statsChanged();
    emit treeStateChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::setSearchQuery(const QString &query) {
    const QByteArray utf8 = query.toUtf8();
    m_rowModel->beginFullReset();
    m_treeModel->beginFullReset();
    rust_core_set_search_query(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_treeModel->endFullReset();
    m_rowModel->endFullReset();
    emit statsChanged();
    emit treeStateChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::setViewportWidth(int width) {
    if (width <= 0) {
        return;
    }
    if (rust_core_columns(m_core) == qMax(1, (width - 84) / (rust_core_cell_size(m_core) + 10))) {
        return;
    }
    m_rowModel->beginFullReset();
    const bool changed = rust_core_set_viewport_width(m_core, width);
    m_rowModel->endFullReset();
    if (changed) {
        emit gridConfigChanged();
        ++m_minimapRevision;
        emit minimapChanged();
    }
}

void BridgeController::setCellSize(int size, int viewportWidth) {
    m_rowModel->beginFullReset();
    const bool changed = rust_core_set_cell_size(m_core, size, viewportWidth);
    m_rowModel->endFullReset();
    if (changed) {
        emit gridConfigChanged();
        ++m_minimapRevision;
        emit minimapChanged();
        int32_t listRow = 0;
        int32_t headerRow = 0;
        if (rust_core_current_grid_rows(m_core, &listRow, &headerRow)) {
            emit ensureVisibleRequested(listRow, headerRow);
        }
    }
}

void BridgeController::resetZoomToFit() {
    rust_core_reset_zoom_to_fit(m_core);
    emit zoomChanged();
    emit panChanged();
}

void BridgeController::setExplicitZoom(double factor) {
    rust_core_set_explicit_zoom(m_core, factor);
    emit zoomChanged();
}

void BridgeController::stepZoom(double currentEffectiveScale, double multiplier) {
    rust_core_step_zoom(m_core, currentEffectiveScale, multiplier);
    emit zoomChanged();
}

void BridgeController::setPanNorm(double normX, double normY) {
    if (rust_core_set_pan_norm(m_core, normX, normY)) {
        emit panChanged();
    }
}

void BridgeController::togglePixelGrid() {
    rust_core_toggle_pixel_grid(m_core);
    emit pixelGridChanged();
}

QString BridgeController::samplePixelColor(int x, int y) const {
    QMutexLocker lock(&m_fullCache->mutex);
    if (m_fullCache->path != m_curPath || m_fullCache->image.isNull()) {
        return {};
    }
    if (x < 0 || y < 0 || x >= m_fullCache->image.width() || y >= m_fullCache->image.height()) {
        return {};
    }
    const QColor c = m_fullCache->image.pixelColor(x, y);
    if (c.alpha() < 255) {
        return QString::asprintf("#%02X%02X%02X (α=%d)", c.red(), c.green(), c.blue(), c.alpha());
    }
    return QString::asprintf("#%02X%02X%02X", c.red(), c.green(), c.blue());
}

void BridgeController::requestViewerZoomMultiplier(double multiplier) {
    emit viewerZoomStepRequested(multiplier);
}

void BridgeController::requestViewerPan(int dxScreen, int dyScreen) {
    emit viewerPanRequested(dxScreen, dyScreen);
}

void BridgeController::requestOpenFolderDialog() {
    emit openFolderDialogRequested();
}

void BridgeController::requestFocusPathBar() {
    emit focusPathBarRequested();
}

void BridgeController::requestFocusSearchBar() {
    emit focusSearchBarRequested();
}

void BridgeController::requestAdjustCellSize(int delta) {
    emit adjustCellSizeRequested(delta);
}

void BridgeController::requestOpenSettings() {
    emit openSettingsRequested();
}

// ── Automated Self-Test & Stress Suite ───────────────────────────────────────

namespace {

void send_key(QWindow *win, Qt::Key key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QCoreApplication::sendEvent(win, &press);
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QCoreApplication::sendEvent(win, &release);
    QCoreApplication::processEvents();
}

int run_automated_self_test(QQuickWindow *win, BridgeController *ctrl) {
    auto fail = [](const char *msg) -> int {
        fprintf(stderr, "SELF-TEST FAILED: %s\n", msg);
        return 1;
    };

    win->resize(1020, 700);
    QCoreApplication::processEvents();

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        return fail("Could not create QTemporaryDir");
    }
    const QString outer = tmp.path();
    const QString root = outer + QStringLiteral("/gallery");
    QDir().mkpath(root + QStringLiteral("/2025-trip/day1"));
    QDir().mkpath(root + QStringLiteral("/pixel-sprites"));

    auto writeChecker = [](const QString &path, int w, int h, QColor c1, QColor c2) {
        QImage img(w, h, QImage::Format_RGB32);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                img.setPixelColor(x, y, ((x + y) % 2 == 0) ? c1 : c2);
            }
        }
        img.save(path, "PNG");
    };

    writeChecker(outer + QStringLiteral("/outer.png"), 12, 12, QColor(255, 128, 0), QColor(0, 128, 255));
    for (int i = 1; i <= 5; ++i) {
        writeChecker(
            root + QString::asprintf("/root_%02d.png", i),
            8,
            8,
            QColor(255, 0, 0),
            QColor(0, 255, 255)
        );
    }
    writeChecker(root + QStringLiteral("/2025-trip/trip_1.png"), 16, 10, QColor(40, 200, 80), QColor(220, 60, 180));
    writeChecker(root + QStringLiteral("/2025-trip/trip_2.png"), 16, 10, QColor(240, 220, 40), QColor(40, 60, 220));
    writeChecker(root + QStringLiteral("/2025-trip/day1/shot_2.png"), 8, 8, QColor(255, 255, 255), QColor(0, 0, 0));
    writeChecker(root + QStringLiteral("/2025-trip/day1/shot_10.png"), 8, 8, QColor(200, 40, 40), QColor(40, 200, 200));
    writeChecker(root + QStringLiteral("/pixel-sprites/hero.png"), 8, 8, QColor(180, 0, 255), QColor(0, 255, 120));

    ctrl->setShowClearSelectionBanner(true);
    ctrl->openDirectory(root);
    ctrl->setCellSize(180, 860); // (860 - 84) / 190 == 4 columns
    QCoreApplication::processEvents();

    if (ctrl->totalPhotos() != 10) return fail("Expected 10 recursive photos");
    if (ctrl->totalSections() != 4) return fail("Expected 4 ls-R sections");

    // 1. Test Multi-Selection (Shift+Right, Ctrl+Right, Ctrl+Space), Clear Banner & Restore (Ctrl+Shift+Z)
    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_Right, Qt::ShiftModifier);
    send_key(win, Qt::Key_Right, Qt::ShiftModifier);
    if (ctrl->selectedCount() != 3) return fail("Shift+Right x2 should select 3 photos");

    send_key(win, Qt::Key_Right, Qt::ControlModifier);
    if (ctrl->cursorPhotoIndex() != 3 || ctrl->selectedCount() != 3) {
        return fail("Ctrl+Right should move cursor without altering selection");
    }

    send_key(win, Qt::Key_Space, Qt::ControlModifier);
    if (ctrl->selectedCount() != 4) return fail("Ctrl+Space should add cursor item to selection");

    // Plain Arrow Left clears selection & shows restore banner
    send_key(win, Qt::Key_Left);
    if (ctrl->selectedCount() != 1 || !ctrl->clearedBannerVisible() || ctrl->clearedSelectionCount() != 4) {
        return fail("Plain arrow should clear multi-selection and show undo banner");
    }

    // Ctrl+Shift+Z restores multi-selection
    send_key(win, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    if (ctrl->selectedCount() != 4 || ctrl->clearedBannerVisible()) {
        return fail("Ctrl+Shift+Z did not restore cleared multi-selection");
    }

    // 2. Test Collapsible Folders via Alt+'
    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_Apostrophe, Qt::AltModifier);
    if (!ctrl->isFolderCollapsed(root)) return fail("Alt+' did not collapse root folder");
    send_key(win, Qt::Key_Apostrophe, Qt::AltModifier);
    if (ctrl->isFolderCollapsed(root)) return fail("Alt+' did not re-expand root folder");

    // 3. Test Alt+F1 3-state File Tree Sidebar
    if (ctrl->treeVisible() || ctrl->treeFocused()) return fail("Tree should start hidden");
    send_key(win, Qt::Key_F1, Qt::AltModifier);
    if (!ctrl->treeVisible() || !ctrl->treeFocused()) return fail("Alt+F1 from hidden must show & focus tree");
    ctrl->setTreeFocused(false);
    if (!ctrl->treeVisible() || ctrl->treeFocused()) return fail("Tree should remain visible when unfocused");
    send_key(win, Qt::Key_F1, Qt::AltModifier);
    if (!ctrl->treeVisible() || !ctrl->treeFocused()) return fail("Alt+F1 from shown+unfocused must focus tree");
    send_key(win, Qt::Key_Down);
    send_key(win, Qt::Key_Return);
    send_key(win, Qt::Key_F1, Qt::AltModifier);
    if (ctrl->treeVisible() || ctrl->treeFocused()) return fail("Alt+F1 from focused must hide tree");

    // 4. Test Clipboard Copy & Paste into subfolder
    ctrl->selectPhoto(0);
    ctrl->copySelectedFiles();
    const QString destSprites = root + QStringLiteral("/pixel-sprites");
    ctrl->pasteFilesInto(destSprites);
    if (!QFileInfo::exists(destSprites + QStringLiteral("/root_01.png"))) {
        return fail("Paste into pixel-sprites did not copy root_01.png");
    }

    // 5. Test Viewer Persistent 200% Zoom & 1600% Zero-Blur Pixel Rendering
    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_Return);
    if (ctrl->viewMode() != QStringLiteral("viewer")) return fail("Enter did not enter viewer mode");

    send_key(win, Qt::Key_2);
    if (ctrl->zoomMode() != QStringLiteral("explicit") || ctrl->zoomPercent() != 200) {
        return fail("Key_2 did not set 200% explicit zoom");
    }
    send_key(win, Qt::Key_Right);
    send_key(win, Qt::Key_Right);
    if (ctrl->zoomPercent() != 200) return fail("200% zoom did not persist across Right presses");

    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_9);
    QCoreApplication::processEvents();

    auto *viewerImg = win->findChild<QQuickItem *>(QStringLiteral("viewerPhotoImage"));
    if (!viewerImg || viewerImg->smooth() || viewerImg->property("mipmap").toBool() || viewerImg->antialiasing()) {
        return fail("viewerPhotoImage must have smooth/mipmap/antialiasing == false");
    }

    const QImage frame = win->grabWindow();
    const QPointF sceneOrigin = viewerImg->mapToScene(QPointF(0, 0));
    const int ox = qRound(sceneOrigin.x());
    const int oy = qRound(sceneOrigin.y());
    const int iw = qRound(viewerImg->width());
    const int ih = qRound(viewerImg->height());
    if (iw != 128 || ih != 128) return fail("Expected 8x8 @ 1600% == 128x128 screen size");

    bool sawRed = false, sawCyan = false;
    for (int sy = oy + 2; sy < oy + ih - 2; ++sy) {
        for (int sx = ox + 2; sx < ox + iw - 2; ++sx) {
            const QColor c = frame.pixelColor(sx, sy);
            const bool isRed = (c.red() == 255 && c.green() == 0 && c.blue() == 0);
            const bool isCyan = (c.red() == 0 && c.green() == 255 && c.blue() == 255);
            if (!isRed && !isCyan) return fail("Detected blurred pixel at 1600% zoom");
            sawRed |= isRed;
            sawCyan |= isCyan;
        }
    }
    if (!sawRed || !sawCyan) return fail("Checkerboard colors missing");

    // Escape & Alt+Up
    send_key(win, Qt::Key_Escape);
    if (ctrl->viewMode() != QStringLiteral("overview")) return fail("Escape did not return to overview");
    send_key(win, Qt::Key_Up, Qt::AltModifier);
    if (ctrl->totalPhotos() < 12) return fail("Alt+Up did not ascend to outer parent directory");

    printf("SELF-TEST PASSED: multi-selection + undo banner, Alt+' collapse, Alt+F1 3-state file tree, clipboard paste, persistent zoom, and 1600%% zero-blur pixels all verified!\n");
    return 0;
}

} // namespace

// ── Entry Point Called From Rust ─────────────────────────────────────────────

extern "C" int cpp_run_kirigami_app(
    int argc,
    char **argv,
    void *init_cfg,
    const uint8_t *main_qml_ptr,
    size_t main_qml_len,
    const uint8_t *overview_qml_ptr,
    size_t overview_qml_len,
    const uint8_t *viewer_qml_ptr,
    size_t viewer_qml_len,
    bool self_test_mode,
    const uint8_t *screenshot_dir_ptr,
    size_t screenshot_dir_len
) {
    KIconTheme::initTheme();

    QApplication app(argc, argv);
    QImageReader::setAllocationLimit(1024);

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }

    KAboutData about(
        QStringLiteral("photos-overview"),
        QStringLiteral("Photos Overview"),
        QStringLiteral("0.3.0"),
        QStringLiteral("Recursive ls-R folder photo overview & pixel-exact viewer"),
        KAboutLicense::GPL_V3,
        QStringLiteral("Built with Rust, Qt6 QML & KDE Kirigami")
    );
    KAboutData::setApplicationData(about);
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("folder-pictures")));

    const QList<QByteArray> fmts = QImageReader::supportedImageFormats();
    for (const QByteArray &fmt : fmts) {
        rust_core_add_ext(
            init_cfg,
            reinterpret_cast<const uint8_t *>(fmt.constData()),
            static_cast<size_t>(fmt.size())
        );
    }
    auto *core = static_cast<AppCore *>(rust_core_create_from_cfg(init_cfg));
    CoreGuard coreGuard(core);

    QTemporaryDir qmlDir;
    if (!qmlDir.isValid()) {
        fprintf(stderr, "Error: Failed to create temporary QML runtime directory.\n");
        return 1;
    }
    auto writeQml = [&](const char *name, const uint8_t *ptr, size_t len) -> bool {
        QFile f(qmlDir.filePath(QString::fromUtf8(name)));
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        const qint64 written = f.write(reinterpret_cast<const char *>(ptr), static_cast<qint64>(len));
        f.close();
        return written == static_cast<qint64>(len);
    };
    if (!writeQml("Main.qml", main_qml_ptr, main_qml_len)
        || !writeQml("OverviewPage.qml", overview_qml_ptr, overview_qml_len)
        || !writeQml("PhotoViewerPage.qml", viewer_qml_ptr, viewer_qml_len)) {
        fprintf(stderr, "Error: Failed to unpack embedded QML files.\n");
        return 1;
    }

    auto thumbCache = std::make_shared<ThumbLruCache>();
    auto fullCache = std::make_shared<LastFullImageCache>();

    BridgeController controller(core, fullCache, [thumbCache]() { thumbCache->clear(); });

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("thumb"), new NearestThumbProvider(thumbCache));
    engine.addImageProvider(QStringLiteral("full"), new ExactFullProvider(fullCache));
    engine.rootContext()->setContextProperty(QStringLiteral("appController"), &controller);

    const QUrl mainUrl = QUrl::fromLocalFile(qmlDir.filePath(QStringLiteral("Main.qml")));
    engine.load(mainUrl);
    if (engine.rootObjects().isEmpty()) {
        fprintf(stderr, "Error: Failed to load Kirigami Main.qml.\n");
        return 1;
    }

    auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!win) {
        fprintf(stderr, "Error: Root QML object is not a QQuickWindow.\n");
        return 1;
    }

    WindowKeyFilter keyFilter(win, &controller, &engine);
    win->installEventFilter(&keyFilter);

    if (self_test_mode) {
        int code = 1;
        QTimer::singleShot(80, [&]() {
            code = run_automated_self_test(win, &controller);
            app.exit(code);
        });
        return app.exec();
    }

    if (screenshot_dir_len > 0 && screenshot_dir_ptr != nullptr) {
        const QString outDir = QString::fromUtf8(
            reinterpret_cast<const char *>(screenshot_dir_ptr),
            static_cast<qsizetype>(screenshot_dir_len)
        );
        QDir().mkpath(outDir);
        QTimer::singleShot(250, [&, outDir]() {
            win->resize(1240, 780);
            controller.setTreeVisible(true);
            controller.togglePhotoSelection(1);
            controller.togglePhotoSelection(2);
            QCoreApplication::processEvents();
            QTimer::singleShot(250, [&, outDir]() {
                win->grabWindow().save(outDir + QStringLiteral("/01_overview_v3.png"));
                controller.setTreeVisible(false);
                controller.openPhotoAt(0);
                controller.setExplicitZoom(8.0);
                controller.togglePixelGrid();
                QCoreApplication::processEvents();
                QTimer::singleShot(150, [&, outDir]() {
                    win->grabWindow().save(outDir + QStringLiteral("/02_viewer_v3.png"));
                    app.exit(0);
                });
            });
        });
    }

    return app.exec();
}
