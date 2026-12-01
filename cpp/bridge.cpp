#include "bridge.h"
#include "navigation.h"
#include "photogrid.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <list>
#include <utility>
#include <vector>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QCursor>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QPainterPath>
#include <QQuickAsyncImageProvider>
#include <QRegularExpression>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>
#include <QPainter>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImageIOHandler>
#include <QImageReader>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMetaObject>
#include <QMimeData>
#include <QMutexLocker>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <KAboutData>
#include <KDirWatch>
#include <KIO/ApplicationLauncherJob>
#include <KIO/DeleteOrTrashJob>
#include <KIO/DropJob>
#include <KIO/FileUndoManager>
#include <KIO/JobUiDelegateFactory>
#include <KIO/OpenFileManagerWindowJob>
#include <KIO/RenameFileDialog>
#include <KJobUiDelegate>
#include <KJobWidgets>
#include <KNewFileMenu>
#include <KPropertiesDialog>
#include <KShell>
#include <KUrlCompletion>
#include <KActionCollection>
#include <KIconTheme>

// ── Extern "C" Rust Core FFI Declarations ────────────────────────────────────

using WriteStrFn = void (*)(void *ctx, const uint8_t *ptr, size_t len);

extern "C" {
size_t rust_qml_file_count();
void rust_qml_file(size_t idx, WriteStrFn cb, void *name_ctx, void *source_ctx);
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
bool rust_core_undo_selection(AppCore *core);
bool rust_core_redo_selection(AppCore *core);
void rust_core_record_selection(AppCore *core);
bool rust_core_go_up_directory(AppCore *core);
bool rust_core_tree_raise_top(AppCore *core);
bool rust_core_tree_lower_top(AppCore *core);
void rust_core_set_zoom_raw(AppCore *core, double factor);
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
    bool *out_is_collapsed,
    bool *out_is_loading,
    bool *out_is_flattened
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
    bool *out_is_location,
    bool *out_is_loading
);
bool rust_core_tree_move_up(AppCore *core);
bool rust_core_tree_move_down(AppCore *core);
bool rust_core_tree_select_row(AppCore *core, int32_t row);
bool rust_core_tree_toggle_expand(AppCore *core, int32_t row);
bool rust_core_tree_expand_or_enter(AppCore *core);
bool rust_core_tree_collapse_or_parent(AppCore *core);
int32_t rust_core_tree_activate_row(AppCore *core, int32_t row, int32_t *out_scrolled_row);
int32_t rust_core_tree_click_row(AppCore *core, int32_t row, int32_t *out_scrolled_row);
bool rust_core_unselect(AppCore *core);
void rust_core_cursor_up(AppCore *core, WriteStrFn cb, void *ctx);
void rust_core_set_view_scroll(AppCore *core, double y);
double rust_core_take_restore_scroll(AppCore *core);
bool rust_core_tree_top_is_fs_root(const AppCore *core);
void rust_core_set_tree_top_is_fs_root(AppCore *core, bool pinned);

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
bool rust_core_select_all(AppCore *core);
void rust_core_begin_band(AppCore *core);
bool rust_core_update_band(
    AppCore *core, const int32_t *indices, size_t len, const uint8_t *folders, size_t folders_len,
    int32_t mode
);
void rust_core_end_band(AppCore *core, int32_t mode, int32_t last);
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

bool rust_core_enter_subfolder(AppCore *core);
bool rust_core_open_directory(AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_go_back(AppCore *core);
bool rust_core_go_forward(AppCore *core);
void rust_core_refresh(AppCore *core);
bool rust_core_poll(AppCore *core);
bool rust_core_is_loading(const AppCore *core);
void rust_core_set_blocking(AppCore *core, bool blocking);
bool rust_core_is_folder_flattened(const AppCore *core, const uint8_t *ptr, size_t len);
void rust_core_take_unwatched(AppCore *core, size_t limit, WriteStrFn cb, void *ctx);
bool rust_core_directory_changed(AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_file_changed(AppCore *core, const uint8_t *ptr, size_t len);
void rust_core_toggle_show_hidden(AppCore *core);
bool rust_core_show_hidden(const AppCore *core);
bool rust_core_set_columns(AppCore *core, int32_t columns);
bool rust_core_invert_selection(AppCore *core);
void rust_core_collect_deletable_paths(const AppCore *core, WriteStrFn cb, void *ctx);
bool rust_core_toggle_flattened(AppCore *core, const uint8_t *ptr, size_t len);
bool rust_core_aggregate_selection(AppCore *core, bool recursive);
bool rust_core_in_aggregate(const AppCore *core);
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
    // Enough to hold a few screens of several folders, so going back is instant
    qsizetype maxBytes = qsizetype(384) * 1024 * 1024;
    qsizetype bytes = 0;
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
            bytes += img.sizeInBytes() - it.value()->second.sizeInBytes();
            it.value()->second = img;
            items.splice(items.begin(), items, it.value());
            return;
        }
        items.emplace_front(key, img);
        lookup.insert(key, items.begin());
        bytes += img.sizeInBytes();
        while (bytes > maxBytes && items.size() > 1) {
            auto last = std::prev(items.end());
            bytes -= last->second.sizeInBytes();
            lookup.remove(last->first);
            items.pop_back();
        }
    }

    // Whatever size of this file is cached, for use as a drag image.
    QImage any(const QString &path) {
        QMutexLocker lock(&mutex);
        for (const auto &item : items) {
            if (item.first.first == path) {
                return item.second;
            }
        }
        return {};
    }

    void clear() {
        QMutexLocker lock(&mutex);
        lookup.clear();
        items.clear();
        bytes = 0;
    }
};

// Thumbnails are reduced with filtering (nearest neighbour would alias badly);
// small pictures are left alone and enlarged pixel-exactly by the view.
QImage decode_thumbnail(const QString &filePath, int maxDim) {
    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    // Decoding straight to the wanted size is several times faster for JPEG than
    // reading every pixel first (the square bound is the same either way up)
    const QSize full = reader.size();
    if (full.isValid() && (full.width() > maxDim || full.height() > maxDim)) {
        reader.setScaledSize(full.scaled(maxDim, maxDim, Qt::KeepAspectRatio));
    }
    QImage decoded = reader.read();
    if (decoded.isNull()) {
        return make_fallback_tile(64);
    }
    if (decoded.width() > maxDim || decoded.height() > maxDim) {
        decoded = decoded.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return decoded;
}

class ThumbResponse : public QQuickImageResponse, public QRunnable {
public:
    ThumbResponse(std::shared_ptr<ThumbLruCache> cache, QString path, int maxDim)
        : m_cache(std::move(cache)), m_path(std::move(path)), m_maxDim(maxDim) {
        setAutoDelete(false); // Qt Quick owns the response
    }

    void run() override {
        if (!m_cancelled.load() && !m_cache->tryGet({m_path, m_maxDim}, &m_image)) {
            m_image = decode_thumbnail(m_path, m_maxDim);
            m_cache->insert({m_path, m_maxDim}, m_image);
        }
        emit finished();
    }

    void cancel() override { m_cancelled.store(true); }

    QQuickTextureFactory *textureFactory() const override {
        return QQuickTextureFactory::textureFactoryForImage(m_image);
    }

private:
    std::shared_ptr<ThumbLruCache> m_cache;
    QString m_path;
    int m_maxDim;
    QImage m_image;
    std::atomic<bool> m_cancelled{false};
};

class NearestThumbProvider : public QQuickAsyncImageProvider {
public:
    explicit NearestThumbProvider(std::shared_ptr<ThumbLruCache> cache) : m_cache(std::move(cache)) {
        // Decoding must never starve the rendering of frames.
        m_pool.setMaxThreadCount(qMax(2, QThread::idealThreadCount() / 2));
        m_pool.setThreadPriority(QThread::LowPriority);
    }

    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override {
        int maxDim = 384;
        if (requestedSize.isValid()) {
            const int req = qMax(requestedSize.width(), requestedSize.height());
            if (req > 0 && req <= 128) {
                maxDim = 128;
            } else if (req > 128 && req <= 256) {
                maxDim = 256;
            } else if (req > 256 && req <= 512) {
                maxDim = 512;
            } else if (req > 512 && req <= 1024) {
                maxDim = 768;
            } else if (req > 1024) {
                maxDim = 1536;
            }
        }
        auto *response = new ThumbResponse(m_cache, decode_provider_id(id), maxDim);
        // Newest requests first: they are what has just scrolled into view.
        static std::atomic<int> priority{0};
        m_pool.start(response, ++priority);
        return response;
    }

private:
    std::shared_ptr<ThumbLruCache> m_cache;
    QThreadPool m_pool;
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
    WindowKeyFilter(QQuickWindow *win, BridgeController *ctrl, KeyboardNavigator *nav, QObject *parent = nullptr)
        : QObject(parent), m_win(win), m_ctrl(ctrl), m_nav(nav) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched != m_win) {
            return false;
        }
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove
            || event->type() == QEvent::Drop) {
            return handleDrag(static_cast<QDropEvent *>(event));
        }
        if (event->type() == QEvent::DragLeave) {
            dropTargetAt(QPointF(-1, -1));
            return false;
        }
        // Real pointer input and moves focus away from the Tab ring.
        if (event->spontaneous()) {
            if (event->type() == QEvent::MouseButtonPress) {
                m_nav->hideAccelerators();
                m_nav->clearFocus();
                releaseReadOnlyText(static_cast<QMouseEvent *>(event)->position());
            } else if (event->type() == QEvent::Wheel) {
                m_nav->hideAccelerators();
            }
        }
        if (event->type() == QEvent::KeyRelease
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Alt) {
            m_nav->altReleased();
        }
        if (event->type() != QEvent::KeyPress) {
            return false;
        }
        auto *ke = static_cast<QKeyEvent *>(event);
        int key = ke->key();
        // Holding Alt on its own brings up the button accelerators.
        if (key == Qt::Key_Alt) {
            if (!(ke->modifiers() & ~Qt::AltModifier) && !ke->isAutoRepeat()) {
                m_nav->altPressed();
            }
            return false;
        }
        if (key == Qt::Key_Shift || key == Qt::Key_Control
            || key == Qt::Key_Meta || key == Qt::Key_AltGr || key == Qt::Key_unknown) {
            return false;
        }
        if (key == Qt::Key_Enter) {
            key = Qt::Key_Return;
        }
        const Qt::KeyboardModifiers mods = ke->modifiers() & ~Qt::KeypadModifier;

        // Pane resize mode is modal: it takes every key, and only mode switches
        // get past it.
        if (m_win->property("resizeMode").toBool() && !m_win->property("modalOpen").toBool()) {
            if (dispatchShortcut(key == Qt::Key_Backtab ? Qt::Key_Tab : key, mods,
                                 {QStringLiteral("normal_mode"), QStringLiteral("resize_mode"),
                                  QStringLiteral("focus_main"), QStringLiteral("quit")})) {
                return true;
            }
            QMetaObject::invokeMethod(
                m_win, "paneKey", Q_ARG(QVariant, key), Q_ARG(QVariant, int(mods))
            );
            return true;
        }

        // Breadcrumb mode owns its keys, even though Tab focus sits on a crumb.
        if (!m_ctrl->pendingPath().isEmpty() && mods == Qt::NoModifier && key != Qt::Key_Tab
            && !m_win->property("modalOpen").toBool() && m_ctrl->handleBreadcrumbKey(key)) {
            return true;
        }
        // The prime cursor moves only while the main view has the keyboard. Navigating
        // from the view element itself brings the cursor back.
        if (!m_win->property("modalOpen").toBool() && isCursorKey(key) && !(mods & Qt::AltModifier)
            && !isTyping() && !m_ctrl->treeFocused()) {
            if (m_nav->mainFocused()) {
                m_nav->clearFocus();
            } else {
                const QQuickItem *item = m_nav->focusItem();
                // A slider keeps its arrows; other widgets simply ignore them.
                return !(item && item->inherits("QQuickSlider"));
            }
        }
        if (m_nav->handleKey(ke)) {
            return true;
        }
        if (key == Qt::Key_Backtab) {
            key = Qt::Key_Tab; // shortcuts are recorded as Shift+Tab
        }
        // Alt+Shift+<accelerator> focuses that button, unless it is a shortcut.
        if (mods == (Qt::AltModifier | Qt::ShiftModifier) && !m_nav->isBound(QKeyCombination(mods, Qt::Key(key)))
            && m_nav->focusAccelerated(key)) {
            return true;
        }

        // Check if user is actively typing inside a text input (Path bar or SearchField)
        if (QQuickItem *focusItem = m_win->activeFocusItem()) {
            // Selectable status text only claims Copy and Select All.
            const bool readOnly = focusItem->property("readOnly").toBool();
            if (readOnly && (ke->matches(QKeySequence::Copy) || ke->matches(QKeySequence::SelectAll))) {
                return false;
            }
            if (!readOnly
                && (focusItem->inherits("QQuickTextInput") || focusItem->inherits("QQuickTextEdit"))) {
                return dispatchShortcut(key, mods, {QStringLiteral("toggle_tree"), QStringLiteral("go_up"),
                                                    QStringLiteral("tree_up"), QStringLiteral("focus_back"),
                                                    QStringLiteral("focus_main"), QStringLiteral("normal_mode"),
                                                    QStringLiteral("open_menu"), QStringLiteral("resize_mode")});
            }
        }

        // Check if a modal dialog / drawer / context menu is open on rootWin
        if (m_win->property("modalOpen").toBool()) {
            return dispatchShortcut(key, mods, {QStringLiteral("toggle_tree")});
        }

        // The focused File Tree owns the unmodified navigation keys, like any KDE tree view.
        // Everything with modifiers (Alt+Up/Left/Right, ...) falls through to the shortcuts.
        if (m_ctrl->treeFocused() && mods == Qt::NoModifier) {
            switch (key) {
            case Qt::Key_Up:
                m_ctrl->treeMoveUp();
                return true;
            case Qt::Key_Down:
                m_ctrl->treeMoveDown();
                return true;
            case Qt::Key_PageUp:
                m_ctrl->treeMoveBy(-10);
                return true;
            case Qt::Key_PageDown:
                m_ctrl->treeMoveBy(10);
                return true;
            case Qt::Key_Home:
                m_ctrl->treeMoveBy(-1000000);
                return true;
            case Qt::Key_End:
                m_ctrl->treeMoveBy(1000000);
                return true;
            case Qt::Key_Right:
                m_ctrl->treeExpandOrEnter();
                return true;
            case Qt::Key_Left:
                m_ctrl->treeCollapseOrParent();
                return true;
            case Qt::Key_Return:
            case Qt::Key_Space:
                m_ctrl->treeActivateRow(m_ctrl->treeCurrentIndex());
                return true;
            default:
                break;
            }
        }

        if (dispatchShortcut(key, mods, {})) {
            return true;
        }

        // Cursor movement is view navigation rather than a configurable command.
        if (mods & (Qt::AltModifier | Qt::MetaModifier)) {
            return false;
        }
        if (m_ctrl->viewMode() == QStringLiteral("viewer")) {
            switch (key) {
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
        const int navMode = (mods & Qt::ControlModifier) ? 1 : ((mods & Qt::ShiftModifier) ? 2 : 0);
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
        default:
            return false;
        }
    }

private:
    // The folder under a point, as the QML layout knows it; also highlights it.
    QString dropTargetAt(const QPointF &position) {
        QVariant folder;
        QMetaObject::invokeMethod(
            m_win, "dropTargetAt", Q_RETURN_ARG(QVariant, folder),
            Q_ARG(QVariant, position.x()), Q_ARG(QVariant, position.y())
        );
        return folder.toString();
    }

    bool handleDrag(QDropEvent *event) {
        if (!event->mimeData()->hasUrls()) {
            return false;
        }
        const QString folder = dropTargetAt(event->position());
        // Dropping items back into the folder they are in does nothing.
        bool useful = false;
        const QList<QUrl> urls = event->mimeData()->urls();
        for (const QUrl &url : urls) {
            const QString path = url.toLocalFile();
            useful = useful || !url.isLocalFile()
                || (QFileInfo(path).path() != folder && path != folder);
        }
        if (folder.isEmpty() || !useful) {
            event->ignore();
        } else {
            event->setDropAction(event->proposedAction());
            event->accept();
        }
        if (event->type() == QEvent::Drop) {
            dropTargetAt(QPointF(-1, -1));
            if (!folder.isEmpty() && useful) {
                m_ctrl->dropOnto(event, folder);
            }
        }
        return true;
    }

    static bool isCursorKey(int key) {
        return key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down
            || key == Qt::Key_Home || key == Qt::Key_End || key == Qt::Key_PageUp
            || key == Qt::Key_PageDown;
    }

    bool isTyping() const {
        const QQuickItem *item = m_win->activeFocusItem();
        return item && !item->property("readOnly").toBool()
            && (item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit"));
    }

    // Clicking elsewhere gives the keyboard back to the view.
    void releaseReadOnlyText(const QPointF &scene) {
        QQuickItem *item = m_win->activeFocusItem();
        if (!item || !item->property("readOnly").toBool() || m_win->property("modalOpen").toBool()
            || item->contains(item->mapFromScene(scene))) {
            return;
        }
        if (auto *stage = m_win->findChild<QQuickItem *>(QStringLiteral("canvasStage"))) {
            stage->forceActiveFocus();
        }
    }

    static QKeySequence makeSequence(const QList<QKeyCombination> &keys) {
        const QKeyCombination none = QKeyCombination::fromCombined(0);
        return QKeySequence(
            keys.value(0, none), keys.value(1, none), keys.value(2, none), keys.value(3, none)
        );
    }

    // Triggers the configured action bound to this key press (including multi-key
    // sequences). A non-empty `only` restricts which actions may fire.
    bool dispatchShortcut(int key, Qt::KeyboardModifiers mods, const QStringList &only) {
        const int context = m_ctrl->treeFocused() ? BridgeController::TreeContext
            : m_ctrl->viewMode() == QStringLiteral("viewer") ? BridgeController::ViewerContext
                                                             : BridgeController::OverviewContext;

        QList<Qt::KeyboardModifiers> variants{mods};
        // Symbols such as '+' or '"' already encode Shift in the key itself.
        const bool symbol = key > Qt::Key_Space && key <= Qt::Key_AsciiTilde
            && !(key >= Qt::Key_A && key <= Qt::Key_Z) && !(key >= Qt::Key_0 && key <= Qt::Key_9);
        if (symbol && (mods & Qt::ShiftModifier)) {
            variants.append(mods & ~Qt::ShiftModifier);
        }

        while (true) {
            bool partial = false;
            QList<QKeyCombination> partialKeys;
            for (const Qt::KeyboardModifiers m : std::as_const(variants)) {
                QList<QKeyCombination> keys = m_pending;
                keys.append(QKeyCombination(m, static_cast<Qt::Key>(key)));
                const QKeySequence typed = makeSequence(keys);
                const QList<QAction *> actions = m_ctrl->actionCollection()->actions();
                for (QAction *action : actions) {
                    if (!(action->data().toInt() & context)
                        || (!only.isEmpty() && !only.contains(action->objectName()))) {
                        continue;
                    }
                    const QList<QKeySequence> shortcuts = action->shortcuts();
                    for (const QKeySequence &shortcut : shortcuts) {
                        if (shortcut.isEmpty()) {
                            continue;
                        }
                        const auto match = typed.matches(shortcut);
                        if (match == QKeySequence::ExactMatch) {
                            m_pending.clear();
                            // Resize mode starts on the focused pane, so it must stay known
                            if (action->objectName() != QStringLiteral("focus_back")
                                && action->objectName() != QStringLiteral("focus_main")
                                && action->objectName() != QStringLiteral("resize_mode")) {
                                m_nav->clearFocus();
                            }
                            action->trigger();
                            return true;
                        }
                        if (match == QKeySequence::PartialMatch && !partial) {
                            partial = true;
                            partialKeys = keys;
                        }
                    }
                }
            }
            if (partial) {
                m_pending = partialKeys;
                return true;
            }
            if (m_pending.isEmpty()) {
                return false;
            }
            // The chord was abandoned: retry this key on its own.
            m_pending.clear();
        }
    }

    QList<QKeyCombination> m_pending;
private:
    QQuickWindow *m_win;
    BridgeController *m_ctrl;
    KeyboardNavigator *m_nav;
};

} // namespace

// ── OverviewRowModel Implementation ──────────────────────────────────────────

OverviewRowModel::OverviewRowModel(AppCore *core, QObject *parent)
    : QAbstractListModel(parent), m_core(core) {
    sync();
}

int OverviewRowModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_rows.size());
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
        {IsLoadingRole, QByteArrayLiteral("isLoading")},
        {IsFlattenedRole, QByteArrayLiteral("isFlattened")},
    };
}

QVariant OverviewRowModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
        return {};
    }
    return m_rows.at(index.row()).values.value(role);
}

QVariantMap OverviewRowModel::rowData(int row) const {
    QVariantMap out;
    if (row >= 0 && row < m_rows.size()) {
        const QHash<int, QByteArray> names = roleNames();
        for (auto it = names.cbegin(); it != names.cend(); ++it) {
            out.insert(QString::fromLatin1(it.value()), m_rows.at(row).values.value(it.key()));
        }
    }
    return out;
}

QVector<OverviewRowModel::Row> OverviewRowModel::readRows() const {
    const int count = rust_core_row_count(m_core);
    QVector<Row> rows;
    rows.reserve(count);
    for (int row = 0; row < count; ++row) {
        const bool isHeader = rust_core_row_is_header(m_core, row);
        QString heading, folderPath, folderName;
        int32_t directCount = 0;
        bool isRoot = false;
        int32_t secIndex = 0;
        size_t childDirCount = 0;
        bool isCollapsed = false;
        bool isLoading = false;
        bool isFlattened = false;
        rust_core_row_section_info(
            m_core, row, &write_qstring, &heading, &folderPath, &folderName, &directCount,
            &isRoot, &secIndex, &childDirCount, &isCollapsed, &isLoading, &isFlattened
        );

        QVariantList childDirs;
        QVariantList photos;
        QString key = QStringLiteral("H") + folderPath;
        if (isHeader) {
            for (size_t i = 0; i < childDirCount; ++i) {
                QString name, path;
                if (rust_core_row_child_dir_at(m_core, row, i, &write_qstring, &name, &path)) {
                    childDirs.append(QVariantMap{{QStringLiteral("name"), name},
                                                 {QStringLiteral("path"), path}});
                }
            }
        } else {
            const size_t n = rust_core_row_photo_count(m_core, row);
            for (size_t c = 0; c < n; ++c) {
                int32_t index = 0;
                QString name, path, thumb, rel;
                if (rust_core_row_photo_at(
                        m_core, row, c, &index, &write_qstring, &name, &path, &thumb, &rel
                    )) {
                    if (c == 0) {
                        key = QStringLiteral("P") + path;
                    }
                    photos.append(QVariantMap{{QStringLiteral("globalIndex"), index},
                                              {QStringLiteral("fileName"), name},
                                              {QStringLiteral("filePath"), path},
                                              {QStringLiteral("thumbUrl"), thumb},
                                              {QStringLiteral("relFolder"), rel}});
                }
            }
        }
        rows.append({key, {
            {RowTypeRole, isHeader ? QStringLiteral("header") : QStringLiteral("photos")},
            {HeadingRole, heading},
            {FolderPathRole, folderPath},
            {FolderNameRole, folderName},
            {DirectCountRole, directCount},
            {IsRootRole, isRoot},
            {ChildDirsRole, childDirs},
            {PhotosRole, photos},
            {SectionIndexRole, secIndex},
            {IsCollapsedRole, isCollapsed},
            {IsLoadingRole, isLoading},
            {IsFlattenedRole, isFlattened},
        }});
    }
    return rows;
}

void OverviewRowModel::sync() {
    QVector<Row> next = readRows();
    QSet<QString> wanted;
    for (const Row &row : std::as_const(next)) {
        wanted.insert(row.key);
    }

    // Drop the rows that are gone, in contiguous runs.
    for (qsizetype last = m_rows.size() - 1; last >= 0; --last) {
        if (wanted.contains(m_rows.at(last).key)) {
            continue;
        }
        qsizetype first = last;
        while (first > 0 && !wanted.contains(m_rows.at(first - 1).key)) {
            --first;
        }
        beginRemoveRows({}, static_cast<int>(first), static_cast<int>(last));
        m_rows.remove(first, last - first + 1);
        endRemoveRows();
        last = first;
    }

    QSet<QString> present;
    for (const Row &row : std::as_const(m_rows)) {
        present.insert(row.key);
    }
    for (qsizetype i = 0; i < next.size(); ++i) {
        if (i < m_rows.size() && m_rows.at(i).key == next.at(i).key) {
            if (m_rows.at(i).values != next.at(i).values) {
                m_rows[i] = next.at(i);
                const QModelIndex changed = index(static_cast<int>(i));
                emit dataChanged(changed, changed);
            }
        } else if (!present.contains(next.at(i).key)) {
            qsizetype end = i + 1;
            while (end < next.size() && !present.contains(next.at(end).key)) {
                ++end;
            }
            beginInsertRows({}, static_cast<int>(i), static_cast<int>(end - 1));
            for (qsizetype j = i; j < end; ++j) {
                m_rows.insert(j, next.at(j));
            }
            endInsertRows();
            i = end - 1;
        } else {
            // Rows changed order: start over.
            beginResetModel();
            m_rows = std::move(next);
            endResetModel();
            return;
        }
    }
}

// ── FolderTreeModel Implementation ───────────────────────────────────────────

FolderTreeModel::FolderTreeModel(AppCore *core, QObject *parent)
    : QAbstractListModel(parent), m_core(core) {
    sync();
}

int FolderTreeModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_rows.size());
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
        {IsLocationRole, QByteArrayLiteral("isLocation")},
        {TreeLoadingRole, QByteArrayLiteral("isLoading")},
    };
}

QVariant FolderTreeModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
        return {};
    }
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case NameRole:
        return row.name;
    case PathRole:
        return row.path;
    case RelPathRole:
        return row.relPath;
    case DepthRole:
        return row.depth;
    case HasChildrenRole:
        return row.hasChildren;
    case IsExpandedRole:
        return row.isExpanded;
    case PhotoCountRole:
        return row.photoCount;
    case IsLocationRole:
        return row.isLocation;
    case TreeLoadingRole:
        return row.isLoading;
    default:
        return {};
    }
}

void FolderTreeModel::sync() {
    const int n = rust_core_tree_row_count(m_core);
    QVector<Row> next;
    next.reserve(n);
    for (int i = 0; i < n; ++i) {
        Row row;
        int32_t depth = 0;
        int32_t photoCount = 0;
        if (rust_core_tree_row_info(
                m_core, i, &write_qstring, &row.name, &row.path, &row.relPath, &depth,
                &row.hasChildren, &row.isExpanded, &photoCount, &row.isLocation,
                &row.isLoading
            )) {
            row.depth = depth;
            row.photoCount = photoCount;
            next.append(row);
        }
    }

    const int oldSize = static_cast<int>(m_rows.size());
    const int newSize = static_cast<int>(next.size());
    int head = 0;
    while (head < oldSize && head < newSize && m_rows[head].path == next[head].path) {
        ++head;
    }
    int tail = 0;
    while (tail < oldSize - head && tail < newSize - head
           && m_rows[oldSize - 1 - tail].path == next[newSize - 1 - tail].path) {
        ++tail;
    }

    if (oldSize - head - tail > 0) {
        beginRemoveRows({}, head, oldSize - tail - 1);
        m_rows.remove(head, oldSize - head - tail);
        endRemoveRows();
    }
    if (newSize - head - tail > 0) {
        beginInsertRows({}, head, newSize - tail - 1);
        for (int i = head; i < newSize - tail; ++i) {
            m_rows.insert(i, next[i]);
        }
        endInsertRows();
    }
    m_rows = std::move(next);
    if (!m_rows.isEmpty()) {
        emit dataChanged(index(0), index(static_cast<int>(m_rows.size()) - 1));
    }
}

// ── BridgeController Implementation ──────────────────────────────────────────

BridgeController::BridgeController(
    AppCore *core,
    std::shared_ptr<LastFullImageCache> fullCache,
    std::function<void()> clearThumbsFn,
    std::function<QImage(const QString &)> thumbnailFn,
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

    rust_core_set_tree_top_is_fs_root(
        m_core, settings.value(QStringLiteral("treeTopIsFsRoot"), false).toBool()
    );

    m_overviewZoom = qBound(0.6, settings.value(QStringLiteral("overviewZoom"), 1.0).toDouble(), 2.5);
    m_treeZoom = qBound(0.6, settings.value(QStringLiteral("treeZoom"), 1.0).toDouble(), 2.5);
    m_dragIncludesFolders = settings.value(QStringLiteral("dragIncludesFolders"), true).toBool();
    rust_core_set_cell_size(m_core, qRound(m_imageSize * m_overviewZoom), 0);

    setupActions();
    m_treeCurrentPath = m_treeModel->data(
        m_treeModel->index(rust_core_tree_current_index(m_core)), FolderTreeModel::PathRole
    ).toString();

    m_thumbnailFn = std::move(thumbnailFn);
    m_recent = settings.value(QStringLiteral("recentLocations")).toStringList();

    // KDE's file watcher (inotify, or polling where the filesystem needs it)
    m_watcher = new KDirWatch(this);
    m_changeDelay = new QTimer(this);
    m_changeDelay->setSingleShot(true);
    m_changeDelay->setInterval(250);
    connect(m_changeDelay, &QTimer::timeout, this, &BridgeController::applyWatchedChanges);
    auto note = [this](const QString &path) {
        m_changed.insert(path);
        if (!m_changeDelay->isActive()) {
            m_changeDelay->start();
        }
    };
    connect(m_watcher, &KDirWatch::dirty, this, note);
    connect(m_watcher, &KDirWatch::created, this, note);
    connect(m_watcher, &KDirWatch::deleted, this, note);
    connect(this, &BridgeController::rootPathChanged, this, &BridgeController::rememberLocation);

    m_completion = new KUrlCompletion(KUrlCompletion::DirCompletion);
    m_completion->setParent(this);
    m_completion->setCompletionMode(KCompletion::CompletionPopup);
    connect(m_completion, &KCompletion::matches, this, &BridgeController::completionsReady);

    m_poll = new QTimer(this);
    m_poll->setInterval(120);
    connect(m_poll, &QTimer::timeout, this, &BridgeController::collectListings);

    syncCurrentPhotoCache(false);
}

// ── Asynchronous Folder Loading ──────────────────────────────────────────────

void BridgeController::watchLoading() {
    // Everything listed gets watched, so that it can be trusted from then on.
    if (m_watcher) {
        QStringList fresh;
        rust_core_take_unwatched(m_core, 4096, &append_qstringlist, &fresh);
        for (const QString &dir : std::as_const(fresh)) {
            m_watcher->addDir(dir, KDirWatch::WatchFiles);
        }
    }
    const bool loading = rust_core_is_loading(m_core);
    if (loading && !m_poll->isActive()) {
        m_poll->start();
    } else if (!loading) {
        m_poll->stop();
    }
    if (loading != m_loading) {
        m_loading = loading;
        emit loadingChanged();
    }
}

// Publishes listings that changed underneath the view.
void BridgeController::showDiskChanges() {
    m_rowModel->sync();
    m_treeModel->sync();
    emit treeStateChanged();
    emit statsChanged();

    const bool hadPhoto = m_cachedIndex >= 0;
    // Arriving files must not end breadcrumb mode.
    const QString pending = m_pendingPath;
    syncCurrentPhotoCache(false);
    setPendingPath(pending);
    if (!hadPhoto && m_cachedIndex >= 0) {
        int32_t listRow = 0;
        int32_t headerRow = 0;
        if (rust_core_current_grid_rows(m_core, &listRow, &headerRow)) {
            emit ensureVisibleRequested(listRow, headerRow);
        }
    }
}

void BridgeController::collectListings() {
    if (rust_core_poll(m_core)) {
        showDiskChanges();
    }
    watchLoading();
}

void BridgeController::applyWatchedChanges() {
    const QSet<QString> changed = std::exchange(m_changed, {});
    QSet<QString> directories;
    bool changedAny = false;
    for (const QString &path : changed) {
        const QFileInfo info(path);
        if (info.isFile()) {
            // Rewritten in place: its thumbnail is stale.
            const QByteArray utf8 = path.toUtf8();
            if (m_clearThumbsFn) {
                m_clearThumbsFn();
            }
            changedAny |= rust_core_file_changed(
                m_core, reinterpret_cast<const uint8_t *>(utf8.constData()), static_cast<size_t>(utf8.size())
            );
            directories.insert(info.path());
        } else {
            directories.insert(path);
            if (!info.exists()) {
                directories.insert(info.path());
            }
        }
    }
    for (const QString &dir : std::as_const(directories)) {
        const QByteArray utf8 = dir.toUtf8();
        changedAny |= rust_core_directory_changed(
            m_core, reinterpret_cast<const uint8_t *>(utf8.constData()), static_cast<size_t>(utf8.size())
        );
        if (!QFileInfo::exists(dir)) {
            m_watcher->removeDir(dir);
        }
    }
    if (changedAny) {
        showDiskChanges();
    }
    watchLoading();
}

bool BridgeController::inAggregate() const {
    return rust_core_in_aggregate(m_core);
}

void BridgeController::toggleFlattened(const QString &folderPath) {
    const QByteArray utf8 = folderPath.toUtf8();
    const bool changed = rust_core_toggle_flattened(
        m_core, reinterpret_cast<const uint8_t *>(utf8.constData()), static_cast<size_t>(utf8.size())
    );
    m_rowModel->sync();
    if (changed) {
        emit statsChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::aggregateSelection(bool recursive) {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    if (!rust_core_aggregate_selection(m_core, recursive)) {
        return;
    }
    m_rowModel->sync();
    if (wasViewer) {
        emit viewModeChanged();
    }
    emit rootPathChanged();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

QStringList BridgeController::reservedAccelerators() const {
    QStringList reserved;
    const QList<QAction *> actions = m_actions->actions();
    for (const QAction *action : actions) {
        const QList<QKeySequence> shortcuts = action->shortcuts();
        for (const QKeySequence &keys : shortcuts) {
            if (keys.isEmpty()) {
                continue;
            }
            const Qt::KeyboardModifiers mods = keys[0].keyboardModifiers() & ~Qt::ShiftModifier;
            const int key = keys[0].key();
            if (mods == Qt::AltModifier && key > Qt::Key_Space && key <= Qt::Key_AsciiTilde) {
                const QString character = QString(QChar(static_cast<char16_t>(key)).toLower());
                if (!reserved.contains(character)) {
                    reserved.append(character);
                }
            }
        }
    }
    return reserved;
}

// ── Configurable Keyboard Shortcuts ──────────────────────────────────────────

void BridgeController::setupActions() {
    m_actions = new KActionCollection(this, QStringLiteral("photos-overview"));
    m_actions->setComponentDisplayName(QStringLiteral("Photos Overview"));

    auto add = [this](const char *name, const QString &text, const char *icon, int context,
                      const QList<QKeySequence> &keys, std::function<void()> fn) {
        auto *action = new QAction(QIcon::fromTheme(QString::fromLatin1(icon)), text, m_actions);
        action->setData(context);
        m_actions->addAction(QString::fromLatin1(name), action);
        KActionCollection::setDefaultShortcuts(action, keys);
        connect(action, &QAction::triggered, this, std::move(fn));
    };
    auto inViewer = [this]() { return rust_core_is_viewer_mode(m_core); };
    using K = QKeySequence;
    const int any = AnyContext, grid = OverviewContext, view = ViewerContext, mainView = MainContext,
              tree = TreeContext, panes = OverviewContext | TreeContext;

    add("open_folder", QStringLiteral("Open Folder…"), "folder-open", any, {K(Qt::CTRL | Qt::Key_O)},
        [this] { requestOpenFolderDialog(); });
    add("edit_location", QStringLiteral("Edit Location"), "edit-entry", any, {K(Qt::CTRL | Qt::Key_L)},
        [this] { requestFocusPathBar(); });
    add("filter", QStringLiteral("Filter Photos"), "search", grid, {K(Qt::CTRL | Qt::Key_F)},
        [this] { requestFocusSearchBar(); });
    add("refresh", QStringLiteral("Refresh"), "view-refresh", any, {K(Qt::Key_F5)},
        [this] { refresh(); });
    add("fullscreen", QStringLiteral("Full Screen"), "view-fullscreen", any, {K(Qt::Key_F11)}, [this] {
        if (m_window) {
            if (m_window->visibility() == QWindow::FullScreen) {
                m_window->showNormal();
            } else {
                m_window->showFullScreen();
            }
        }
    });
    add("quit", QStringLiteral("Quit"), "application-exit", any,
        {K(Qt::CTRL | Qt::Key_Q), K(Qt::Key_Q)}, [] { QCoreApplication::quit(); });
    add("settings", QStringLiteral("Configure Photos Overview…"), "configure", any,
        {K(Qt::CTRL | Qt::Key_Comma)}, [this] { requestOpenSettings(); });
    add("configure_shortcuts", QStringLiteral("Configure Keyboard Shortcuts…"),
        "configure-shortcuts", any, {K(Qt::CTRL | Qt::ALT | Qt::Key_Comma)},
        [this] { configureShortcuts(); });
    add("escape", QStringLiteral("Deselect / Close View"), "edit-select-none", any, {K(Qt::Key_Escape)},
        [this] { escape(); });
    add("toggle_tree_top", QStringLiteral("Keep \"/\" at the Top of the Folder Tree"), "folder-root", any,
        {K(Qt::CTRL | Qt::ALT | Qt::Key_R)}, [this] { toggleTreeTop(); });

    add("toggle_tree", QStringLiteral("Show / Focus Folders Panel"), "view-sidetree", any,
        {K(Qt::ALT | Qt::Key_F1)}, [this] { toggleFileTreeFocus(); });
    add("go_up", QStringLiteral("Move Prime Folder Up"), "go-up", mainView, {K(Qt::ALT | Qt::Key_Up)},
        [this] { goUpDirectory(); });
    add("cursor_to_parent", QStringLiteral("Move Cursor to Enclosing Folder"), "go-parent-folder", grid,
        {K(Qt::ALT | Qt::SHIFT | Qt::Key_Up)}, [this] { moveCursorToParent(); });
    add("focus_breadcrumb", QStringLiteral("Focus Prime Folder in Breadcrumbs"), "go-jump-locationbar", any,
        {K(Qt::ALT | Qt::Key_L)}, [this] { focusBreadcrumb(); });
    add("focus_back", QStringLiteral("Undo Focus Jump"), "edit-undo", any,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab)}, [this] {
            if (m_navigator) {
                m_navigator->focusBack();
            }
        });
    add("tree_up", QStringLiteral("Raise Folder Tree Top"), "go-up", tree, {K(Qt::ALT | Qt::Key_Up)},
        [this] { raiseTreeTop(); });
    add("tree_down", QStringLiteral("Lower Folder Tree Top"), "go-down", tree, {K(Qt::ALT | Qt::Key_Down)},
        [this] { lowerTreeTop(); });
    add("tree_copy", QStringLiteral("Copy Tree Folder"), "edit-copy", tree, {K(Qt::CTRL | Qt::Key_C)},
        [this] { copySinglePath(treeCurrentFolder()); });
    add("tree_cut", QStringLiteral("Cut Tree Folder"), "edit-cut", tree, {K(Qt::CTRL | Qt::Key_X)},
        [this] { cutSinglePath(treeCurrentFolder()); });
    add("tree_paste", QStringLiteral("Paste Into Tree Folder"), "edit-paste", tree, {K(Qt::CTRL | Qt::Key_V)},
        [this] { pasteFilesInto(treeCurrentFolder()); });
    add("zoom_view_in", QStringLiteral("Larger Text and Folders (Focused View)"), "zoom-in", panes,
        {K(Qt::CTRL | Qt::Key_Plus), K(Qt::CTRL | Qt::Key_Equal)}, [this] { zoomView(m_treeFocused, 1); });
    add("zoom_view_out", QStringLiteral("Smaller Text and Folders (Focused View)"), "zoom-out", panes,
        {K(Qt::CTRL | Qt::Key_Minus)}, [this] { zoomView(m_treeFocused, -1); });
    add("zoom_view_reset", QStringLiteral("Reset Text and Folder Size (Focused View)"), "zoom-original", panes,
        {K(Qt::CTRL | Qt::Key_0)}, [this] { resetViewZoom(m_treeFocused); });
    add("enter_subfolder", QStringLiteral("Enter Current Subfolder"), "go-down", mainView,
        {K(Qt::ALT | Qt::Key_Down), K(Qt::CTRL | Qt::Key_Return)},
        [this] { enterCurrentPhotoSubfolder(); });
    add("go_back", QStringLiteral("Back"), "go-previous", any, {K(Qt::ALT | Qt::Key_Left)},
        [this] { goBack(); });
    add("go_forward", QStringLiteral("Forward"), "go-next", any, {K(Qt::ALT | Qt::Key_Right)},
        [this] { goForward(); });

    add("view_photo", QStringLiteral("View Photo / Back to Overview"), "view-preview", mainView,
        {K(Qt::Key_Return), K(Qt::Key_Space)}, [this] { toggleViewMode(); });
    add("toggle_recursive", QStringLiteral("Recursive Subfolders"), "view-list-tree", grid,
        {K(Qt::Key_R)}, [this] { toggleRecursive(); });
    add("toggle_empty", QStringLiteral("Show Empty Subfolders"), "folder", grid, {K(Qt::Key_E)},
        [this] { toggleShowEmptyFolders(); });
    add("collapse_folder", QStringLiteral("Collapse / Expand Folder"), "view-list-details", grid,
        {K(Qt::ALT | Qt::Key_Apostrophe), K(Qt::ALT | Qt::Key_QuoteDbl)},
        [this] { toggleCollapseSelectedOrCurrent(); });
    add("toggle_selection", QStringLiteral("Toggle Selection of Current Item"), "edit-select", grid,
        {K(Qt::CTRL | Qt::Key_Space)}, [this] { toggleCursorSelection(); });
    add("select_all", QStringLiteral("Select All"), "edit-select-all", grid,
        {K(Qt::CTRL | Qt::Key_A)}, [this] { selectAll(); });
    add("open_menu", QStringLiteral("Open Application Menu"), "application-menu", any,
        {K(Qt::ALT | Qt::Key_M)}, [this] { emit openMenuRequested(); });
    add("focus_main", QStringLiteral("Focus Main View"), "view-grid", any, {K(Qt::ALT | Qt::Key_F2)},
        [this] { focusMainView(); });
    add("resize_mode", QStringLiteral("Pane Resize Mode"), "transform-scale", any,
        {K(Qt::ALT | Qt::Key_Percent)}, [this] { emit resizeModeRequested(true); });
    add("normal_mode", QStringLiteral("Normal Mode"), "dialog-cancel", any,
        {K(Qt::ALT | Qt::Key_Escape)}, [this] { focusMainView(); });
    add("context_menu", QStringLiteral("Open Context Menu"), "application-menu", any,
        {K(Qt::Key_Menu), K(Qt::SHIFT | Qt::Key_F10)}, [this] { requestContextMenu(); });
    add("move_to_trash", QStringLiteral("Move to Trash"), "user-trash", any, {K(Qt::Key_Delete)},
        [this] { moveToTrash(); });
    add("delete", QStringLiteral("Delete"), "edit-delete", any, {K(Qt::SHIFT | Qt::Key_Delete)},
        [this] { deletePermanently(); });
    add("rename", QStringLiteral("Rename…"), "edit-rename", any, {K(Qt::Key_F2)},
        [this] { renameItems(); });
    add("new_folder", QStringLiteral("Create Folder…"), "folder-new", any,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_N)}, [this] { createFolder(); });
    add("properties", QStringLiteral("Properties"), "document-properties", any,
        {K(Qt::ALT | Qt::Key_Return)}, [this] { showProperties(); });
    add("open_with", QStringLiteral("Open With…"), "document-open", any, {},
        [this] { openWithDialog(); });
    add("show_in_file_manager", QStringLiteral("Show in File Manager"), "system-file-manager", any, {},
        [this] { showInFileManager(); });
    add("undo_file", QStringLiteral("Undo File Operation"), "edit-undo", any, {K(Qt::CTRL | Qt::Key_Z)},
        [this] { undoFileOperation(); });
    add("show_hidden", QStringLiteral("Show Hidden Files"), "view-hidden", any, {K(Qt::CTRL | Qt::Key_H)},
        [this] { toggleShowHidden(); });
    add("deselect_all", QStringLiteral("Deselect All"), "edit-select-none", grid,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_A)}, [this] { deselectAll(); });
    add("invert_selection", QStringLiteral("Invert Selection"), "edit-select-invert", grid,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_I)}, [this] { invertSelection(); });
    add("flatten_folder", QStringLiteral("Flatten Subfolders"), "view-list-details", grid,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_F)}, [this] { toggleFlattened(); });
    add("aggregate_recursive", QStringLiteral("Aggregate Selection (With Subfolders)"), "view-list-icons", grid,
        {K(Qt::CTRL | Qt::Key_G)}, [this] { aggregateSelection(true); });
    add("aggregate_direct", QStringLiteral("Aggregate Selection (Direct Images)"), "view-list-icons", grid,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_G)}, [this] { aggregateSelection(false); });
    add("restore_selection", QStringLiteral("Undo Selection Change"), "edit-undo", grid,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), K(Qt::ALT | Qt::Key_Z)}, [this] { undoSelection(); });
    add("redo_selection", QStringLiteral("Redo Selection Change"), "edit-redo", grid,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_Y)}, [this] { redoSelection(); });

    add("copy_files", QStringLiteral("Copy Files"), "edit-copy", mainView,
        {K(Qt::CTRL | Qt::Key_C)}, [this] { copySelectedFiles(); });
    add("copy_image", QStringLiteral("Copy Image Pixels"), "image-x-generic", mainView,
        {K(Qt::CTRL | Qt::SHIFT | Qt::Key_C)}, [this] { copyImage(); });
    add("copy_location", QStringLiteral("Copy File Location"), "edit-copy-path", mainView,
        {K(Qt::CTRL | Qt::ALT | Qt::Key_C)}, [this] { copyFileLocation(); });
    add("cut_files", QStringLiteral("Cut"), "edit-cut", mainView, {K(Qt::CTRL | Qt::Key_X)},
        [this] { cutSelectedFiles(); });
    add("paste_files", QStringLiteral("Paste"), "edit-paste", mainView, {K(Qt::CTRL | Qt::Key_V)},
        [this] { pasteFiles(); });

    add("zoom_in", QStringLiteral("Zoom In / Larger Images"), "zoom-in", mainView,
        {K(Qt::Key_Plus), K(Qt::Key_Equal)}, [this, inViewer] {
            if (inViewer()) {
                requestViewerZoomMultiplier(1.25);
            } else {
                requestAdjustCellSize(24);
            }
        });
    add("zoom_out", QStringLiteral("Zoom Out / Smaller Images"), "zoom-out", mainView,
        {K(Qt::Key_Minus), K(Qt::Key_Underscore)}, [this, inViewer] {
            if (inViewer()) {
                requestViewerZoomMultiplier(1.0 / 1.25);
            } else {
                requestAdjustCellSize(-24);
            }
        });

    add("close_viewer", QStringLiteral("Close Photo View"), "view-grid", view,
        {K(Qt::Key_Backspace)}, [this] { closeViewer(); });
    add("prev_photo", QStringLiteral("Previous Photo"), "arrow-left", view, {K(Qt::Key_Left)},
        [this] { moveLeft(0); });
    add("next_photo", QStringLiteral("Next Photo"), "arrow-right", view, {K(Qt::Key_Right)},
        [this] { moveRight(0); });
    add("zoom_fit", QStringLiteral("Fit to Window"), "zoom-fit-best", view,
        {K(Qt::Key_0), K(Qt::Key_F)}, [this] { resetZoomToFit(); });
    struct Preset { const char *name; int percent; Qt::Key key; };
    for (const Preset &p : {Preset{"zoom_100", 100, Qt::Key_1}, Preset{"zoom_200", 200, Qt::Key_2},
                            Preset{"zoom_300", 300, Qt::Key_3}, Preset{"zoom_400", 400, Qt::Key_4},
                            Preset{"zoom_800", 800, Qt::Key_8}, Preset{"zoom_1600", 1600, Qt::Key_9}}) {
        const double factor = p.percent / 100.0;
        add(p.name, QStringLiteral("Zoom to %1%").arg(p.percent), "zoom-original", view, {K(p.key)},
            [this, factor] { setExplicitZoom(factor); });
    }
    add("pixel_grid", QStringLiteral("Pixel Grid"), "view-grid-symbolic", view, {K(Qt::Key_G)},
        [this] { togglePixelGrid(); });
    add("pan_up", QStringLiteral("Pan Up"), "go-up", view,
        {K(Qt::Key_Up), K(Qt::Key_W), K(Qt::Key_K)}, [this] { requestViewerPan(0, 64); });
    add("pan_down", QStringLiteral("Pan Down"), "go-down", view,
        {K(Qt::Key_Down), K(Qt::Key_S), K(Qt::Key_J)}, [this] { requestViewerPan(0, -64); });
    add("pan_left", QStringLiteral("Pan Left"), "go-previous", view,
        {K(Qt::SHIFT | Qt::Key_Left), K(Qt::Key_A), K(Qt::Key_H)},
        [this] { requestViewerPan(64, 0); });
    add("pan_right", QStringLiteral("Pan Right"), "go-next", view,
        {K(Qt::SHIFT | Qt::Key_Right), K(Qt::Key_D), K(Qt::Key_L)},
        [this] { requestViewerPan(-64, 0); });

    m_actions->readSettings();
}

QString BridgeController::shortcutLabel(const QString &name) const {
    const QAction *action = m_actions->action(name);
    return action ? action->shortcut().toString(QKeySequence::NativeText) : QString();
}

void BridgeController::setNavigator(KeyboardNavigator *navigator) {
    m_navigator = navigator;
}

void BridgeController::configureShortcuts() {
    emit openShortcutsRequested();
}

QVariantList BridgeController::shortcutActions() const {
    auto describe = [](const QKeySequence &keys) {
        QVariantMap map;
        map.insert(QStringLiteral("keys"), keys.toString(QKeySequence::PortableText));
        map.insert(QStringLiteral("label"), keys.toString(QKeySequence::NativeText));
        return map;
    };
    QList<QAction *> actions = m_actions->actions();
    std::sort(actions.begin(), actions.end(), [](const QAction *a, const QAction *b) {
        return a->text().localeAwareCompare(b->text()) < 0;
    });

    QVariantList out;
    for (const QAction *action : std::as_const(actions)) {
        const QList<QKeySequence> current = action->shortcuts();
        const QList<QKeySequence> defaults =
            KActionCollection::defaultShortcuts(const_cast<QAction *>(action));
        QVariantList defaultList, customList;
        QStringList labels;
        for (const QKeySequence &keys : defaults) {
            QVariantMap map = describe(keys);
            map.insert(QStringLiteral("enabled"), current.contains(keys));
            defaultList.append(map);
        }
        for (const QKeySequence &keys : current) {
            if (keys.isEmpty()) {
                continue;
            }
            labels.append(keys.toString(QKeySequence::NativeText));
            if (!defaults.contains(keys)) {
                customList.append(describe(keys));
            }
        }
        QVariantMap map;
        map.insert(QStringLiteral("name"), action->objectName());
        map.insert(QStringLiteral("text"), action->text());
        map.insert(QStringLiteral("icon"), action->icon().name());
        map.insert(QStringLiteral("summary"), labels.join(QStringLiteral(", ")));
        QString scope;
        switch (action->data().toInt()) {
        case OverviewContext: scope = QStringLiteral("Overview"); break;
        case ViewerContext: scope = QStringLiteral("Photo view"); break;
        case TreeContext: scope = QStringLiteral("Folders panel"); break;
        case MainContext: scope = QStringLiteral("Main view"); break;
        case OverviewContext | TreeContext: scope = QStringLiteral("Overview, folders panel"); break;
        default: scope = QStringLiteral("Everywhere"); break;
        }
        map.insert(QStringLiteral("scope"), scope);
        map.insert(QStringLiteral("defaults"), defaultList);
        map.insert(QStringLiteral("custom"), customList);
        out.append(map);
    }
    return out;
}

// The other action (usable in the same view) that already answers to `keys`.
static QAction *conflictingAction(
    const KActionCollection *collection, const QAction *self, const QKeySequence &keys
) {
    const QList<QAction *> actions = collection->actions();
    for (QAction *other : actions) {
        if (other == self || !(other->data().toInt() & self->data().toInt())) {
            continue;
        }
        if (other->shortcuts().contains(keys)) {
            return other;
        }
    }
    return nullptr;
}

QString BridgeController::portableKeys(const QKeySequence &keys) const {
    return keys.toString(QKeySequence::PortableText);
}

QString BridgeController::shortcutConflict(const QString &name, const QKeySequence &keys) const {
    const QAction *action = m_actions->action(name);
    const QAction *other = action ? conflictingAction(m_actions, action, keys) : nullptr;
    return other ? other->text() : QString();
}

void BridgeController::commitShortcuts(QAction *action, const QList<QKeySequence> &keys) {
    action->setShortcuts(keys);
    m_actions->writeSettings();
    ++m_shortcutRevision;
    emit shortcutsChanged();
}

void BridgeController::addShortcut(const QString &name, const QKeySequence &keys) {
    QAction *action = m_actions->action(name);
    if (!action || keys.isEmpty()) {
        return;
    }
    // A key can only mean one thing in a view, so take it from whoever holds it.
    while (QAction *other = conflictingAction(m_actions, action, keys)) {
        QList<QKeySequence> rest = other->shortcuts();
        rest.removeAll(keys);
        commitShortcuts(other, rest);
    }
    QList<QKeySequence> list = action->shortcuts();
    if (!list.contains(keys)) {
        list.append(keys);
    }
    commitShortcuts(action, list);
}

void BridgeController::removeShortcut(const QString &name, const QString &keys) {
    if (QAction *action = m_actions->action(name)) {
        QList<QKeySequence> list = action->shortcuts();
        list.removeAll(QKeySequence(keys, QKeySequence::PortableText));
        commitShortcuts(action, list);
    }
}

void BridgeController::setDefaultShortcutEnabled(const QString &name, const QString &keys, bool enabled) {
    if (enabled) {
        addShortcut(name, QKeySequence(keys, QKeySequence::PortableText));
    } else {
        removeShortcut(name, keys);
    }
}

void BridgeController::resetShortcut(const QString &name) {
    if (QAction *action = m_actions->action(name)) {
        const QList<QKeySequence> defaults = KActionCollection::defaultShortcuts(action);
        for (const QKeySequence &keys : defaults) {
            addShortcut(name, keys);
        }
        commitShortcuts(action, defaults);
    }
}

void BridgeController::resetAllShortcuts() {
    const QList<QAction *> actions = m_actions->actions();
    for (QAction *action : actions) {
        commitShortcuts(action, KActionCollection::defaultShortcuts(action));
    }
}

// ── Prime Folder, Breadcrumb Pointer & Escape ────────────────────────────────

bool BridgeController::treeTopIsFsRoot() const {
    return rust_core_tree_top_is_fs_root(m_core);
}

void BridgeController::toggleTreeTop() {
    const bool pinned = !treeTopIsFsRoot();
    rust_core_set_tree_top_is_fs_root(m_core, pinned);
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    settings.setValue(QStringLiteral("treeTopIsFsRoot"), pinned);
    notifyTree();
}

void BridgeController::noteScrollPosition(double y) {
    rust_core_set_view_scroll(m_core, y);
}

void BridgeController::setPendingPath(const QString &path) {
    if (m_pendingPath != path) {
        m_pendingPath = path;
        emit pendingPathChanged();
    }
}

void BridgeController::enterPending() {
    const QString target = m_pendingPath;
    setPendingPath(QString());
    if (target != rootPath()) {
        openDirectory(target);
    }
}

void BridgeController::focusBreadcrumb() {
    if (m_treeFocused) {
        setTreeFocused(false);
    }
    setPendingPath(rootPath());
}

bool BridgeController::handleBreadcrumbKey(int key) {
    const QString root = rootPath();
    switch (key) {
    case Qt::Key_Left:
    case Qt::Key_Up:
        setPendingPath(QFileInfo(m_pendingPath).path());
        return true;
    case Qt::Key_Right:
    case Qt::Key_Down: {
        const QString base = m_pendingPath.endsWith(QLatin1Char('/'))
            ? m_pendingPath : m_pendingPath + QLatin1Char('/');
        if (root.startsWith(base)) {
            setPendingPath(base + root.mid(base.size()).section(QLatin1Char('/'), 0, 0));
        }
        return true;
    }
    case Qt::Key_Home:
        setPendingPath(QStringLiteral("/"));
        return true;
    case Qt::Key_End:
        setPendingPath(root);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Space:
        enterPending();
        return true;
    case Qt::Key_Escape:
        setPendingPath(QString());
        if (m_navigator) {
            m_navigator->clearFocus();
        }
        return true;
    default:
        // Anything else leaves breadcrumb mode and means what it usually does.
        setPendingPath(QString());
        return false;
    }
}

void BridgeController::moveCursorToParent() {
    QString above;
    rust_core_cursor_up(m_core, &write_qstring, &above);
    if (above.isEmpty()) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::raiseTreeTop() {
    if (rust_core_tree_raise_top(m_core)) {
        notifyTree();
    }
}

void BridgeController::lowerTreeTop() {
    if (rust_core_tree_lower_top(m_core)) {
        notifyTree();
    }
}

QString BridgeController::treeCurrentFolder() const {
    return m_treeModel->data(m_treeModel->index(treeCurrentIndex()), FolderTreeModel::PathRole).toString();
}

// ── View Zoom ────────────────────────────────────────────────────────────────

void BridgeController::applyViewZoom(bool tree, double zoom) {
    zoom = qBound(0.6, zoom, 2.5);
    double &current = tree ? m_treeZoom : m_overviewZoom;
    if (qFuzzyCompare(current, zoom)) {
        return;
    }
    current = zoom;
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    settings.setValue(tree ? QStringLiteral("treeZoom") : QStringLiteral("overviewZoom"), zoom);
    if (!tree) {
        rust_core_set_cell_size(m_core, qRound(m_imageSize * m_overviewZoom), 0);
        emit gridConfigChanged();
    }
    emit viewZoomChanged();
}

void BridgeController::setViewZoom(bool tree, double zoom) {
    applyViewZoom(tree, zoom);
}

// Wheel notches and keys move between fixed steps; the view animates there.
void BridgeController::zoomView(bool tree, int steps) {
    static constexpr double ladder[] = {0.6, 0.7, 0.8, 0.9, 1.0, 1.1, 1.25, 1.4, 1.6, 1.8, 2.0, 2.25, 2.5};
    constexpr int count = static_cast<int>(std::size(ladder));
    double zoom = tree ? m_treeZoom : m_overviewZoom;
    for (; steps > 0; --steps) {
        const double *next = std::upper_bound(ladder, ladder + count, zoom + 0.005);
        zoom = next == ladder + count ? ladder[count - 1] : *next;
    }
    for (; steps < 0; ++steps) {
        const double *next = std::lower_bound(ladder, ladder + count, zoom - 0.005);
        zoom = next == ladder ? ladder[0] : *(next - 1);
    }
    applyViewZoom(tree, zoom);
}

void BridgeController::resetViewZoom(bool tree) {
    applyViewZoom(tree, 1.0);
}

// Esc undoes the most recent thing: the breadcrumb pointer, then the selection,
// then it closes whichever view is not the main one.
void BridgeController::escape() {
    if (!m_pendingPath.isEmpty()) {
        setPendingPath(QString());
    } else if (m_treeFocused) {
        setTreeVisible(false);
    } else if (rust_core_is_viewer_mode(m_core) && selectedCount() <= 1) {
        closeViewer(); // the one photo on screen is not a selection to drop first
    } else if (rust_core_unselect(m_core)) {
        bumpSelectionAndMinimap();
    } else if (inAggregate()) {
        goBack(); // an aggregate is not the main view
    }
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

bool BridgeController::isFolderFlattened(const QString &folderPath) const {
    const QByteArray utf8 = folderPath.toUtf8();
    return rust_core_is_folder_flattened(
        m_core, reinterpret_cast<const uint8_t *>(utf8.constData()), static_cast<size_t>(utf8.size())
    );
}

void BridgeController::bumpSelectionAndMinimap() {
    rust_core_record_selection(m_core);
    ++m_selectionRevision;
    ++m_minimapRevision;
    emit selectionChanged();
    emit minimapChanged();
}

void BridgeController::syncCurrentPhotoCache(bool emitScroll) {
    setPendingPath(QString());
    if (m_poll) {
        watchLoading();
    }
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

// ── KDE File Actions ─────────────────────────────────────────────────────────

// What a file action applies to. Destructive ones never fall back to whatever
// the cursor happens to be on, and never touch the prime folder or home.
QList<QUrl> BridgeController::actionUrls(bool destructive) const {
    QStringList paths;
    if (m_treeFocused) {
        const QString folder = treeCurrentFolder();
        if (!folder.isEmpty()
            && (!destructive
                || (folder != QStringLiteral("/") && folder != QDir::homePath() && folder != rootPath()))) {
            paths.append(folder);
        }
    } else if (destructive && !rust_core_is_viewer_mode(m_core)) {
        rust_core_collect_deletable_paths(m_core, &append_qstringlist, &paths);
    } else {
        paths = operationPaths();
    }
    QList<QUrl> urls;
    for (const QString &path : std::as_const(paths)) {
        if (QFileInfo::exists(path)) {
            urls.append(QUrl::fromLocalFile(path));
        }
    }
    return urls;
}

void BridgeController::deleteWith(bool permanently) {
    const QList<QUrl> urls = actionUrls(true);
    if (urls.isEmpty()) {
        return;
    }
    // Confirmation follows the user's system-wide KDE settings.
    auto *job = new KIO::DeleteOrTrashJob(
        urls,
        permanently ? KIO::AskUserActionInterface::Delete : KIO::AskUserActionInterface::Trash,
        KIO::AskUserActionInterface::DefaultConfirmation, this
    );
    connect(job, &KJob::result, this, [this](KJob *finished) {
        if (finished->error() && finished->error() != KJob::KilledJobError) {
            emit statusToastRequested(finished->errorString());
        }
    });
    job->start();
}

void BridgeController::moveToTrash() {
    deleteWith(false);
}

void BridgeController::deletePermanently() {
    deleteWith(true);
}

void BridgeController::renameItems() {
    const QList<QUrl> urls = actionUrls(true);
    if (urls.isEmpty()) {
        return;
    }
    KFileItemList items;
    for (const QUrl &url : urls) {
        items.append(KFileItem(url));
    }
    auto *dialog = new KIO::RenameFileDialog(items, nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void BridgeController::createFolder() {
    QString folder;
    if (m_treeFocused) {
        folder = treeCurrentFolder();
    } else {
        QStringList candidates;
        rust_core_collect_paste_candidates(m_core, &append_qstringlist, &candidates);
        folder = candidates.value(0, rootPath());
    }
    auto *menu = new KNewFileMenu(this);
    menu->setWorkingDirectory(QUrl::fromLocalFile(folder));
    menu->createDirectory();
}

void BridgeController::showProperties() {
    QList<QUrl> urls = actionUrls(false);
    if (urls.isEmpty()) {
        urls.append(QUrl::fromLocalFile(rootPath()));
    }
    KPropertiesDialog::showDialog(urls, nullptr, false);
}

void BridgeController::openWithDialog() {
    const QList<QUrl> urls = actionUrls(false);
    if (urls.isEmpty()) {
        return;
    }
    // Without a service, the job asks which application to use.
    auto *job = new KIO::ApplicationLauncherJob(this);
    job->setUrls(urls);
    job->setUiDelegate(KIO::createDefaultJobUiDelegate(KJobUiDelegate::AutoHandlingEnabled, nullptr));
    job->start();
}

void BridgeController::showInFileManager() {
    const QList<QUrl> urls = actionUrls(false);
    if (!urls.isEmpty()) {
        KIO::highlightInFileManager(urls);
    }
}

void BridgeController::undoFileOperation() {
    if (KIO::FileUndoManager::self()->isUndoAvailable()) {
        KIO::FileUndoManager::self()->undo();
    } else {
        emit statusToastRequested(QStringLiteral("There is no file operation to undo"));
    }
}

void BridgeController::dropOnto(QDropEvent *event, const QString &folder) {
    // As in Dolphin: a held modifier moves, copies or links; otherwise a menu asks.
    KIO::DropJob *job = KIO::drop(event, QUrl::fromLocalFile(folder));
    KJobWidgets::setWindow(job, nullptr);
    connect(job, &KJob::result, this, [this](KJob *finished) {
        if (finished->error() && finished->error() != KJob::KilledJobError) {
            emit statusToastRequested(finished->errorString());
        }
    });
}

bool BridgeController::showHidden() const {
    return rust_core_show_hidden(m_core);
}

void BridgeController::toggleShowHidden() {
    rust_core_toggle_show_hidden(m_core);
    m_rowModel->sync();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(false);
}

void BridgeController::deselectAll() {
    if (rust_core_unselect(m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::invertSelection() {
    if (rust_core_invert_selection(m_core)) {
        bumpSelectionAndMinimap();
    }
}

QString BridgeController::actionText(const QString &name) const {
    const QAction *action = m_actions->action(name);
    return action ? action->text() : QString();
}

QString BridgeController::actionIcon(const QString &name) const {
    const QAction *action = m_actions->action(name);
    return action ? action->icon().name() : QString();
}

void BridgeController::triggerAction(const QString &name) {
    // Deferred: the menu that asked is still closing, and actions may rebuild views.
    QTimer::singleShot(0, this, [this, name] {
        if (QAction *action = m_actions->action(name)) {
            action->trigger();
        }
    });
}

void BridgeController::focusMainView() {
    emit resizeModeRequested(false);
    setPendingPath(QString());
    setTreeFocused(false);
    emit focusMainRequested(); // drops Tab focus and any text editing
    int32_t listRow = 0;
    int32_t headerRow = 0;
    if (rust_core_current_grid_rows(m_core, &listRow, &headerRow)) {
        emit ensureVisibleRequested(listRow, headerRow);
    }
}

double BridgeController::viewSetting(const QString &name, double fallback) const {
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    return settings.value(QStringLiteral("view/") + name, fallback).toDouble();
}

void BridgeController::saveViewSetting(const QString &name, double value) {
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    settings.setValue(QStringLiteral("view/") + name, value);
}

void BridgeController::requestContextMenu() {
    emit contextMenuRequested();
}

// ── Location Bar ─────────────────────────────────────────────────────────────

void BridgeController::requestCompletions(const QString &text) {
    m_completion->setDir(QUrl::fromLocalFile(rootPath()));
    m_completion->makeCompletion(text);
    // Known folders answer at once; the signal follows for ones still being read.
    emit completionsReady(m_completion->allMatches());
}

// "~", "$VAR", "file://" and paths relative to the prime folder, as KDE accepts.
QString BridgeController::expandPath(const QString &text) const {
    QString path = text.trimmed();
    if (path.startsWith(QStringLiteral("file://"))) {
        return QUrl(path).toLocalFile();
    }
    static const QRegularExpression variable(QStringLiteral("\\$(\\{)?([A-Za-z_][A-Za-z0-9_]*)(?(1)\\})"));
    QRegularExpressionMatch match = variable.match(path);
    for (int i = 0; i < 16 && match.hasMatch(); ++i, match = variable.match(path)) {
        path.replace(match.capturedStart(), match.capturedLength(),
                     qEnvironmentVariable(match.captured(2).toUtf8().constData()));
    }
    path = KShell::tildeExpand(path);
    if (!path.isEmpty() && QDir::isRelativePath(path)) {
        path = QDir(rootPath()).filePath(path);
    }
    return QDir::cleanPath(path);
}

void BridgeController::rememberLocation() {
    const QString path = rootPath();
    if (m_recent.value(0) == path) {
        return;
    }
    m_recent.removeAll(path);
    m_recent.prepend(path);
    m_recent = m_recent.mid(0, 20);
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    settings.setValue(QStringLiteral("recentLocations"), m_recent);
}

void BridgeController::selectAll() {
    if (rust_core_select_all(m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::beginBandSelection() {
    rust_core_begin_band(m_core);
    bumpSelectionAndMinimap();
}

void BridgeController::updateBandSelection(
    const QVariantList &indices, const QStringList &folders, int mode
) {
    std::vector<int32_t> covered;
    covered.reserve(static_cast<size_t>(indices.size()));
    for (const QVariant &v : indices) {
        covered.push_back(v.toInt());
    }
    const QByteArray joined = m_dragIncludesFolders ? folders.join(QChar(u'\0')).toUtf8() : QByteArray();
    if (rust_core_update_band(
            m_core, covered.data(), covered.size(),
            reinterpret_cast<const uint8_t *>(joined.constData()), static_cast<size_t>(joined.size()), mode
        )) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::toggleDragIncludesFolders() {
    m_dragIncludesFolders = !m_dragIncludesFolders;
    QSettings settings(QStringLiteral("KDE"), QStringLiteral("photos-overview"));
    settings.setValue(QStringLiteral("dragIncludesFolders"), m_dragIncludesFolders);
    emit settingsChanged();
}

void BridgeController::startFileDrag() {
    const QStringList paths = operationPaths();
    if (paths.isEmpty() || !m_window) {
        return;
    }
    auto *mime = new QMimeData();
    QList<QUrl> urls;
    for (const QString &path : paths) {
        urls.append(QUrl::fromLocalFile(path));
    }
    mime->setUrls(urls);

    auto *drag = new QDrag(m_window);
    drag->setMimeData(mime);

    // The drag image: the items fanned out like a hand of cards under the cursor.
    constexpr int card = 104, border = 5, maxCards = 5;
    const int shown = static_cast<int>(qMin<qsizetype>(paths.size(), maxCards));
    const QSize canvas(card + 2 * border + shown * 16 + 40, card + 2 * border + shown * 12 + 40);
    const qreal ratio = m_window->devicePixelRatio();
    QPixmap pixmap(canvas * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        // Back to front, so that the first item ends up on top.
        for (int i = shown - 1; i >= 0; --i) {
            const QString &path = paths.at(i);
            QImage image = m_thumbnailFn ? m_thumbnailFn(path) : QImage();
            if (image.isNull()) {
                image = QIcon::fromTheme(QFileInfo(path).isDir() ? QStringLiteral("folder")
                                                                 : QStringLiteral("image-x-generic"))
                            .pixmap(card, card)
                            .toImage();
            }
            const QRectF frame(-card / 2.0 - border, -card / 2.0 - border, card + 2 * border, card + 2 * border);
            painter.save();
            painter.translate(20 + border + card / 2.0 + i * 16, 20 + border + card / 2.0 + i * 12);
            painter.rotate(i == 0 ? -3.0 : (i % 2 ? 5.0 : -6.0) + i);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, 55));
            painter.drawRoundedRect(frame.translated(2, 3), 6, 6);
            painter.setBrush(QApplication::palette().base());
            painter.setPen(QPen(QApplication::palette().mid().color(), 1));
            painter.drawRoundedRect(frame, 6, 6);
            const QSizeF fitted = QSizeF(image.size()).scaled(card, card, Qt::KeepAspectRatio);
            painter.drawImage(QRectF(QPointF(-fitted.width() / 2, -fitted.height() / 2), fitted), image);
            painter.restore();
        }
        if (paths.size() > 1) {
            const QString count = QString::number(paths.size());
            QRectF badge = painter.fontMetrics().boundingRect(count);
            badge = QRectF(0, 0, qMax(badge.width() + 14, 24.0), qMax(badge.height() + 4, 22.0));
            badge.moveTopLeft(QPointF(4, 4));
            painter.setPen(Qt::NoPen);
            painter.setBrush(QApplication::palette().highlight());
            painter.drawRoundedRect(badge, badge.height() / 2, badge.height() / 2);
            painter.setPen(QApplication::palette().highlightedText().color());
            painter.drawText(badge, Qt::AlignCenter, count);
        }
    }
    drag->setPixmap(pixmap);
    drag->setHotSpot(QPoint(28, 28)); // held by the corner of the top card

    const QPointer<QWindow> window = m_window;
    drag->exec(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::CopyAction);

    // The platform drag swallows the button release; deliver one so nothing stays pressed.
    if (window) {
        const QPointF global = QCursor::pos();
        const QPointF local = window->mapFromGlobal(global);
        QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &release);
    }
    // A move happens in the receiving application, possibly a moment later.
    for (const int delay : {400, 2000}) {
        QTimer::singleShot(delay, this, [this, paths] {
            for (const QString &path : paths) {
                if (!QFileInfo::exists(path)) {
                    refresh();
                    return;
                }
            }
        });
    }
}

void BridgeController::endBandSelection(int mode, int lastIndex) {
    rust_core_end_band(m_core, mode, lastIndex);
    syncCurrentPhotoCache(false);
}

void BridgeController::toggleFolderCollapsed(const QString &folderPath) {
    const QByteArray utf8 = folderPath.toUtf8();
    const bool ok = rust_core_toggle_folder_collapsed(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_rowModel->sync();
    if (ok) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::toggleCollapseSelectedOrCurrent() {
    const bool ok = rust_core_toggle_collapse_selected_or_current(m_core);
    m_rowModel->sync();
    if (ok) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::undoSelection() {
    if (rust_core_undo_selection(m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::redoSelection() {
    if (rust_core_redo_selection(m_core)) {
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
        bool isLoading = false;
        bool isFlattened = false;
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
            &isCollapsed,
            &isLoading,
            &isFlattened
        );

        QVariantMap m;
        m.insert(QStringLiteral("isHeader"), isHdr);
        m.insert(QStringLiteral("heading"), heading);
        m.insert(QStringLiteral("directCount"), directCount);
        m.insert(QStringLiteral("sectionIndex"), secIdx);
        m.insert(QStringLiteral("hasChildDirs"), childDirCount > 0);
        int32_t firstIndex = -1;
        if (!isHdr) {
            QString pname, ppath, pthumb, prel;
            rust_core_row_photo_at(m_core, r, 0, &firstIndex, &write_qstring, &pname, &ppath, &pthumb, &prel);
        }
        m.insert(QStringLiteral("firstIndex"), firstIndex);
        m.insert(QStringLiteral("folderPath"), folderPath);
        m.insert(QStringLiteral("isRoot"), isRoot);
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
        emit treeStateChanged();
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

// Publishes core tree changes; scrolls the view only when the current entry moved.
void BridgeController::notifyTree() {
    setPendingPath(QString());
    m_treeModel->sync();
    watchLoading();
    emit treeStateChanged();
    const int row = treeCurrentIndex();
    const QString path =
        m_treeModel->data(m_treeModel->index(row), FolderTreeModel::PathRole).toString();
    if (path != m_treeCurrentPath) {
        m_treeCurrentPath = path;
        emit treeRevealRequested(row);
    }
}

void BridgeController::treeMoveUp() {
    if (rust_core_tree_move_up(m_core)) {
        notifyTree();
    }
}

void BridgeController::treeMoveDown() {
    if (rust_core_tree_move_down(m_core)) {
        notifyTree();
    }
}

void BridgeController::treeMoveBy(int delta) {
    const int count = rust_core_tree_row_count(m_core);
    if (count <= 0) {
        return;
    }
    treeSelectRow(qBound(0, treeCurrentIndex() + delta, count - 1));
}

void BridgeController::treeExpandOrEnter() {
    if (rust_core_tree_expand_or_enter(m_core)) {
        notifyTree();
    }
}

void BridgeController::treeCollapseOrParent() {
    if (rust_core_tree_collapse_or_parent(m_core)) {
        notifyTree();
    }
}

void BridgeController::treeSelectRow(int row) {
    if (rust_core_tree_select_row(m_core, row)) {
        notifyTree();
    }
}

void BridgeController::treeToggleExpand(int row) {
    if (rust_core_tree_toggle_expand(m_core, row)) {
        notifyTree();
    }
}

// Runs a tree navigation that may scroll the overview or change the prime folder.
void BridgeController::treeNavigate(const std::function<int(int32_t *)> &call) {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    int32_t scrolledRow = -1;
    const int result = call(&scrolledRow);
    m_rowModel->sync();

    const bool isViewer = rust_core_is_viewer_mode(m_core);
    if (wasViewer != isViewer) {
        emit viewModeChanged();
    }
    if (result == 2) {
        emit rootPathChanged();
        emit statsChanged();
    }
    notifyTree();
    syncCurrentPhotoCache(result == 2);
    if (result == 1) {
        emit scrollToRowAtTopRequested(scrolledRow);
    } else if (result == 3) {
        emit statusToastRequested(QStringLiteral("No photos in that folder"));
    }
}

void BridgeController::treeClickRow(int row) {
    treeNavigate([this, row](int32_t *out) { return rust_core_tree_click_row(m_core, row, out); });
}

void BridgeController::treeActivateRow(int row) {
    // Entering hands the keyboard to the folder in the main view, so that the
    // next Enter opens it there and makes it the prime folder
    bool shown = false;
    treeNavigate([this, row, &shown](int32_t *out) {
        const int result = rust_core_tree_activate_row(m_core, row, out);
        shown = result == 1 || result == 2;
        return result;
    });
    if (shown) {
        setTreeFocused(false);
        emit focusMainRequested();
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

// What file operations act on: the photo on screen, or the overview's selection.
QStringList BridgeController::operationPaths() const {
    QStringList paths;
    if (rust_core_is_viewer_mode(m_core)) {
        if (!m_curPath.isEmpty()) {
            paths.append(m_curPath);
        }
    } else {
        rust_core_collect_selected_paths(m_core, &append_qstringlist, &paths);
    }
    return paths;
}

void BridgeController::copyFileLocation() {
    QStringList paths = operationPaths();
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
    putPathsOnClipboard(operationPaths(), false);
}

void BridgeController::copySinglePath(const QString &filePath) {
    if (!filePath.isEmpty()) {
        putPathsOnClipboard({filePath}, false);
    }
}

void BridgeController::cutSelectedFiles() {
    putPathsOnClipboard(operationPaths(), true);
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
    m_rowModel->sync();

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
    notifyTree();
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
    const bool changed = rust_core_open_selected_photo(m_core);
    m_rowModel->sync();

    if (changed) {
        notifyTree();
        if (rust_core_is_viewer_mode(m_core) != wasViewer) {
            emit viewModeChanged();
        }
        if (rootPath() != prevRoot) {
            emit rootPathChanged();
            emit statsChanged();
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

// Alt+Up in the main view: the parent becomes the prime folder.
void BridgeController::goUpDirectory() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    const bool ok = rust_core_go_up_directory(m_core);
    m_rowModel->sync();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        notifyTree();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::enterCurrentPhotoSubfolder() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    const bool ok = rust_core_enter_subfolder(m_core);
    m_rowModel->sync();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        notifyTree();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::openDirectory(const QString &pathOrUrl) {
    if (pathOrUrl.isEmpty()) {
        return;
    }
    QString local = expandPath(pathOrUrl);
    if (local.isEmpty()) {
        return;
    }
    const QFileInfo target(local);
    if (!target.exists()) {
        emit statusToastRequested(
            QStringLiteral("“%1” does not exist. Check the location and try again.").arg(local)
        );
        return;
    }
    // A file opens the folder that holds it.
    if (target.isFile()) {
        local = target.path();
    }
    const QByteArray utf8 = local.toUtf8();
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    const bool ok = rust_core_open_directory(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_rowModel->sync();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        notifyTree();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goInHistory(bool forward) {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    const bool ok = forward ? rust_core_go_forward(m_core) : rust_core_go_back(m_core);
    m_rowModel->sync();
    if (!ok) {
        return;
    }
    if (wasViewer) {
        emit viewModeChanged();
    }
    emit rootPathChanged();
    emit statsChanged();
    notifyTree();
    const double scroll = rust_core_take_restore_scroll(m_core);
    syncCurrentPhotoCache(scroll < 0);
    if (scroll >= 0) {
        emit restoreScrollRequested(scroll);
    }
}

void BridgeController::goBack() {
    goInHistory(false);
}

void BridgeController::goForward() {
    goInHistory(true);
}

void BridgeController::refresh() {
    if (m_clearThumbsFn) {
        m_clearThumbsFn();
    }
    rust_core_refresh(m_core);
    m_rowModel->sync();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(false); // stay where the user is
}

void BridgeController::toggleRecursive() {
    rust_core_toggle_recursive(m_core);
    m_rowModel->sync();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

void BridgeController::toggleShowEmptyFolders() {
    rust_core_toggle_empty_folders(m_core);
    m_rowModel->sync();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

void BridgeController::setSearchQuery(const QString &query) {
    const QByteArray utf8 = query.toUtf8();
    rust_core_set_search_query(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_rowModel->sync();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

void BridgeController::setViewportWidth(int width) {
    if (width <= 0) {
        return;
    }
    m_viewportWidth = width;
    if (rust_core_columns(m_core) == qMax(1, (width - 84) / (rust_core_cell_size(m_core) + 10))) {
        return;
    }
    const bool changed = rust_core_set_viewport_width(m_core, width);
    m_rowModel->sync();
    if (changed) {
        emit gridConfigChanged();
        ++m_minimapRevision;
        emit minimapChanged();
    }
}

bool BridgeController::resizeCells(int viewportWidth) {
    const bool changed =
        rust_core_set_cell_size(m_core, qRound(m_imageSize * m_overviewZoom), viewportWidth);
    m_rowModel->sync();
    if (changed) {
        emit gridConfigChanged();
    }
    ++m_minimapRevision;
    emit minimapChanged();
    return changed;
}

void BridgeController::setColumns(int columns) {
    if (rust_core_set_columns(m_core, columns)) {
        m_rowModel->sync();
        emit gridConfigChanged();
        ++m_minimapRevision;
        emit minimapChanged();
    }
}

void BridgeController::pinchCellSize(int size, int viewportWidth) {
    m_imageSize = qBound(18, size, 900); // 0.1x to 5x of the base size
    resizeCells(viewportWidth);
    emit gridConfigChanged();
}

void BridgeController::setCellSize(int size, int viewportWidth) {
    const int clamped = qBound(18, size, 900);
    if (clamped != m_imageSize) {
        pinchCellSize(clamped, viewportWidth);
    }
}

void BridgeController::setZoomRaw(double factor) {
    rust_core_set_zoom_raw(m_core, factor);
    emit zoomChanged();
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
    auto treePath = [ctrl]() {
        auto *model = qobject_cast<QAbstractItemModel *>(ctrl->treeModel());
        return model->data(model->index(ctrl->treeCurrentIndex(), 0), FolderTreeModel::PathRole).toString();
    };
    const QString realRoot = ctrl->rootPath();
    if (treePath() != realRoot) return fail("Tree should start at the prime folder");
    send_key(win, Qt::Key_Down);
    send_key(win, Qt::Key_Return);
    if (treePath() != realRoot + QStringLiteral("/2025-trip") || ctrl->rootPath() != realRoot) {
        return fail("Entering below the prime folder should only scroll");
    }
    // Entering hands the keyboard to that folder in the main view, where the
    // next Enter opens it as the prime folder
    if (ctrl->treeFocused() || ctrl->cursorFolderPath() != realRoot + QStringLiteral("/2025-trip")) {
        return fail("Entering in the tree should focus that folder in the main view");
    }
    send_key(win, Qt::Key_Return);
    if (ctrl->rootPath() != realRoot + QStringLiteral("/2025-trip")) {
        return fail("The second Enter should make the folder the prime folder");
    }
    ctrl->goBack();
    if (ctrl->rootPath() != realRoot) return fail("Back did not return to the previous prime folder");
    ctrl->setTreeFocused(true);
    // In the tree, Alt+Up / Alt+Down move only the tree's top
    auto topPath = [ctrl]() {
        auto *model = qobject_cast<QAbstractItemModel *>(ctrl->treeModel());
        return model->data(model->index(0, 0), FolderTreeModel::PathRole).toString();
    };
    send_key(win, Qt::Key_Up, Qt::AltModifier);
    if (topPath() == realRoot || ctrl->rootPath() != realRoot) {
        return fail("Alt+Up in tree must raise the tree top only");
    }
    send_key(win, Qt::Key_Down, Qt::AltModifier);
    if (topPath() != realRoot) return fail("Alt+Down in tree did not lower the top");

    // Breadcrumb mode: Alt+L, Left, Enter; then history
    send_key(win, Qt::Key_L, Qt::AltModifier);
    if (ctrl->pendingPath() != realRoot) return fail("Alt+L should point at the prime folder");
    send_key(win, Qt::Key_Left);
    send_key(win, Qt::Key_Return);
    if (ctrl->rootPath() == realRoot) return fail("Enter did not open the pointed folder");
    send_key(win, Qt::Key_Left, Qt::AltModifier);
    if (ctrl->rootPath() != realRoot) return fail("Alt+Left did not go back");
    // Alt+Up in the main view moves the prime folder up
    ctrl->setTreeFocused(false);
    send_key(win, Qt::Key_Up, Qt::AltModifier);
    if (ctrl->rootPath() == realRoot) return fail("Alt+Up in the main view did not go up");
    send_key(win, Qt::Key_Left, Qt::AltModifier);
    ctrl->setTreeFocused(true);
    send_key(win, Qt::Key_F1, Qt::AltModifier);
    if (ctrl->treeVisible() || ctrl->treeFocused()) return fail("Alt+F1 from focused must hide tree");

    // Custom shortcuts: any number, defaults switchable, conflicts reassigned
    const QString refreshName = QStringLiteral("refresh");
    QAction *refreshAction = ctrl->actionCollection()->action(refreshName);
    ctrl->addShortcut(refreshName, QKeySequence(Qt::Key_X));
    ctrl->addShortcut(refreshName, QKeySequence(Qt::Key_Y));
    ctrl->addShortcut(refreshName, QKeySequence(Qt::Key_R));
    ctrl->setDefaultShortcutEnabled(refreshName, QStringLiteral("F5"), false);
    if (refreshAction->shortcuts().size() != 3) return fail("Expected three custom shortcuts");
    if (!ctrl->shortcutLabel(QStringLiteral("toggle_recursive")).isEmpty()) {
        return fail("A reassigned shortcut should leave its old action");
    }
    ctrl->resetAllShortcuts();
    if (refreshAction->shortcuts() != QList<QKeySequence>{QKeySequence(Qt::Key_F5)}) {
        return fail("Reset did not restore the default shortcut");
    }

    // Rebinding: several shortcuts per action, including a multi-key sequence
    QAction *recursiveAction = ctrl->actionCollection()->action(QStringLiteral("toggle_recursive"));
    recursiveAction->setShortcuts({QKeySequence(Qt::Key_T), QKeySequence(QKeyCombination(Qt::CTRL | Qt::Key_K), QKeyCombination(Qt::Key_R))});
    send_key(win, Qt::Key_R);
    if (!ctrl->recursive()) return fail("Old shortcut still active after rebinding");
    send_key(win, Qt::Key_T);
    if (ctrl->recursive()) return fail("Primary rebound shortcut did not fire");
    send_key(win, Qt::Key_K, Qt::ControlModifier);
    send_key(win, Qt::Key_R);
    if (!ctrl->recursive()) return fail("Multi-key alternate shortcut did not fire");
    recursiveAction->setShortcuts(KActionCollection::defaultShortcuts(recursiveAction));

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

    // Escape closes the photo, then unselects
    send_key(win, Qt::Key_Escape);
    if (ctrl->viewMode() != QStringLiteral("overview")) return fail("Escape did not return to overview");
    send_key(win, Qt::Key_Escape);
    if (ctrl->selectedCount() != 0) return fail("Escape did not clear the selection");

    printf("SELF-TEST PASSED: multi-selection + undo banner, Alt+' collapse, prime folder navigation, shortcut editing, clipboard paste, persistent zoom, and 1600%% zero-blur pixels all verified!\n");
    return 0;
}

} // namespace

// ── Entry Point Called From Rust ─────────────────────────────────────────────

extern "C" int cpp_run_kirigami_app(
    int argc,
    char **argv,
    void *init_cfg,
    bool self_test_mode,
    const uint8_t *screenshot_dir_ptr,
    size_t screenshot_dir_len
) {
    KIconTheme::initTheme();

    // The self-test must not depend on (or touch) the user's saved shortcuts.
    if (self_test_mode) {
        QStandardPaths::setTestModeEnabled(true);
    }

    // Nor may it overwrite the user's preferences.
    QTemporaryDir testSettings;
    if (self_test_mode) {
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, testSettings.path());
    }

    QApplication app(argc, argv);
    QImageReader::setAllocationLimit(1024);

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }

    KAboutData about(
        QStringLiteral("photos-overview"),
        QStringLiteral("Photos Overview"),
        QStringLiteral(PHOTOS_OVERVIEW_VERSION),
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
    for (size_t i = 0; i < rust_qml_file_count(); ++i) {
        QString name;
        QString source;
        rust_qml_file(i, &write_qstring, &name, &source);
        QFile f(qmlDir.filePath(name));
        const QByteArray bytes = source.toUtf8();
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(bytes) != bytes.size()) {
            fprintf(stderr, "Error: Failed to unpack embedded QML files.\n");
            return 1;
        }
    }

    auto thumbCache = std::make_shared<ThumbLruCache>();
    auto fullCache = std::make_shared<LastFullImageCache>();

    BridgeController controller(
        core, fullCache, [thumbCache]() { thumbCache->clear(); },
        [thumbCache](const QString &path) { return thumbCache->any(path); }
    );

    qmlRegisterType<PhotoGrid>("PhotosOverview", 1, 0, "PhotoGrid");
    qmlRegisterType<PhotoMinimap>("PhotosOverview", 1, 0, "PhotoMinimap");
    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("thumb"), new NearestThumbProvider(thumbCache));
    engine.addImageProvider(QStringLiteral("full"), new ExactFullProvider(fullCache));
    engine.rootContext()->setContextProperty(QStringLiteral("appController"), &controller);
    // The navigator needs the window, which only exists once the QML has loaded.
    engine.rootContext()->setContextProperty(QStringLiteral("keyNav"), nullptr);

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

    controller.setDialogParentWindow(win);
    KeyboardNavigator navigator(win, &controller);
    controller.setNavigator(&navigator);
    QObject::connect(&controller, &BridgeController::focusMainRequested, &navigator, [&] {
        navigator.focusMain();
    });
    // The self-test expects folders to be listed by the time a call returns.
    if (self_test_mode) {
        rust_core_set_blocking(core, true);
    }
    engine.rootContext()->setContextProperty(QStringLiteral("keyNav"), &navigator);
    WindowKeyFilter keyFilter(win, &controller, &navigator, &engine);
    win->installEventFilter(&keyFilter);

    if (self_test_mode) {
        int code = 1;
        win->setProperty("animate", false); // pixels are checked as soon as views change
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
