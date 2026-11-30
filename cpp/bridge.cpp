#include "bridge.h"

#include <cmath>
#include <list>
#include <utility>

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QImageIOHandler>
#include <QImageReader>
#include <QKeyEvent>
#include <QMetaObject>
#include <QMutexLocker>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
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

bool rust_core_is_zoom_explicit(const AppCore *core);
double rust_core_zoom_factor(const AppCore *core);
double rust_core_pan_norm_x(const AppCore *core);
double rust_core_pan_norm_y(const AppCore *core);
bool rust_core_show_pixel_grid(const AppCore *core);

int32_t rust_core_row_count(const AppCore *core);
bool rust_core_row_is_header(const AppCore *core, int32_t row);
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
    size_t *out_child_dir_count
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

bool rust_core_select_photo(AppCore *core, int32_t idx);
bool rust_core_open_photo_at(AppCore *core, int32_t idx);
bool rust_core_open_selected_photo(AppCore *core);
bool rust_core_close_viewer(AppCore *core);

bool rust_core_move_left(AppCore *core);
bool rust_core_move_right(AppCore *core);
bool rust_core_move_up(AppCore *core);
bool rust_core_move_down(AppCore *core);
bool rust_core_jump_rows(AppCore *core, ptrdiff_t delta);
bool rust_core_move_home(AppCore *core);
bool rust_core_move_end(AppCore *core);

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
// Uses Qt6's built-in QQmlImageProviderBase::ForceAsynchronousImageLoading so Qt's own
// QQuickPixmapReader worker thread invokes requestImage() safely off the GUI thread,
// with zero custom QQuickImageResponse cross-thread QObject races!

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
            // STRICT nearest-neighbor downsampling (Qt::FastTransformation): zero blur!
            // Small images (pixel art, sprites, icons) stay 1:1 untouched native pixels!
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
        // Intentionally ignore requestedSize so Qt NEVER pre-scales or filters full-res images!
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
// Guarantees arrow keys, Enter, Esc, Alt+Up/Down/Left/Right, and zoom shortcuts
// ALWAYS work even after clicking Kirigami ActionToolBar buttons, Chips, or ScrollBars!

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

        // Check if user is actively typing inside a text input (e.g. Path bar or SearchField)
        if (QQuickItem *focusItem = m_win->activeFocusItem()) {
            if (focusItem->inherits("QQuickTextInput") || focusItem->inherits("QQuickTextEdit")) {
                if (alt && key == Qt::Key_Up) {
                    m_ctrl->goUpDirectory();
                    return true;
                }
                return false;
            }
        }

        // Check if a modal dialog / drawer is open on rootWin
        if (m_win->property("modalOpen").toBool()) {
            return false;
        }

        // 1. Global directory & window shortcuts (work in BOTH Overview and Viewer!)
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
            switch (key) {
            case Qt::Key_Left:
                m_ctrl->moveLeft();
                return true;
            case Qt::Key_Right:
                m_ctrl->moveRight();
                return true;
            case Qt::Key_Up:
                m_ctrl->moveUp();
                return true;
            case Qt::Key_Down:
                m_ctrl->moveDown();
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
                m_ctrl->movePageUp();
                return true;
            case Qt::Key_PageDown:
                m_ctrl->movePageDown();
                return true;
            case Qt::Key_Home:
                m_ctrl->moveHome();
                return true;
            case Qt::Key_End:
                m_ctrl->moveEnd();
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

        // 3. Single-Photo Viewer mode shortcuts (Persistent Zoom!)
        if (m_ctrl->viewMode() == QStringLiteral("viewer")) {
            switch (key) {
            case Qt::Key_Left:
                if (shift) {
                    m_ctrl->requestViewerPan(64, 0);
                } else {
                    m_ctrl->moveLeft();
                }
                return true;
            case Qt::Key_Right:
                if (shift) {
                    m_ctrl->requestViewerPan(-64, 0);
                } else {
                    m_ctrl->moveRight();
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
                m_ctrl->moveHome();
                return true;
            case Qt::Key_End:
                m_ctrl->moveEnd();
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
            &childDirCount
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
      m_fullCache(std::move(fullCache)),
      m_clearThumbsFn(std::move(clearThumbsFn)) {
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
    if (emitScroll && m_cachedIndex >= 0) {
        int32_t listRow = 0;
        int32_t headerRow = 0;
        if (rust_core_current_grid_rows(m_core, &listRow, &headerRow)) {
            emit ensureVisibleRequested(listRow, headerRow);
        }
    }
}

void BridgeController::selectPhoto(int index) {
    rust_core_select_photo(m_core, index);
    syncCurrentPhotoCache(true);
}

void BridgeController::openPhotoAt(int index) {
    const bool modeChanged = rust_core_open_photo_at(m_core, index);
    syncCurrentPhotoCache(true);
    if (modeChanged) {
        emit viewModeChanged();
    }
}

void BridgeController::openSelectedPhoto() {
    if (rust_core_open_selected_photo(m_core)) {
        emit viewModeChanged();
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

void BridgeController::moveLeft() {
    if (rust_core_move_left(m_core)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveRight() {
    if (rust_core_move_right(m_core)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveUp() {
    if (rust_core_move_up(m_core)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveDown() {
    if (rust_core_move_down(m_core)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::movePageUp() {
    if (rust_core_jump_rows(m_core, -5)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::movePageDown() {
    if (rust_core_jump_rows(m_core, 5)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveHome() {
    if (rust_core_move_home(m_core)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::moveEnd() {
    if (rust_core_move_end(m_core)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goUpDirectory() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    const bool ok = rust_core_go_up_directory(m_core);
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::enterCurrentPhotoSubfolder() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    const bool ok = rust_core_enter_subfolder(m_core);
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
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
    const bool ok = rust_core_open_directory(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goBack() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    const bool ok = rust_core_go_back(m_core);
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::goForward() {
    const bool wasViewer = rust_core_is_viewer_mode(m_core);
    m_rowModel->beginFullReset();
    const bool ok = rust_core_go_forward(m_core);
    m_rowModel->endFullReset();
    if (ok) {
        if (wasViewer) {
            emit viewModeChanged();
        }
        emit rootPathChanged();
        emit statsChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::refresh() {
    if (m_clearThumbsFn) {
        m_clearThumbsFn();
    }
    m_rowModel->beginFullReset();
    rust_core_refresh(m_core);
    m_rowModel->endFullReset();
    emit statsChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::toggleRecursive() {
    m_rowModel->beginFullReset();
    rust_core_toggle_recursive(m_core);
    m_rowModel->endFullReset();
    emit statsChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::toggleShowEmptyFolders() {
    m_rowModel->beginFullReset();
    rust_core_toggle_empty_folders(m_core);
    m_rowModel->endFullReset();
    emit statsChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::setSearchQuery(const QString &query) {
    const QByteArray utf8 = query.toUtf8();
    m_rowModel->beginFullReset();
    rust_core_set_search_query(
        m_core,
        reinterpret_cast<const uint8_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size())
    );
    m_rowModel->endFullReset();
    emit statsChanged();
    syncCurrentPhotoCache(true);
}

void BridgeController::setViewportWidth(int width) {
    if (width <= 0) {
        return;
    }
    if (rust_core_columns(m_core) == qMax(1, (width - 28) / (rust_core_cell_size(m_core) + 10))) {
        return;
    }
    m_rowModel->beginFullReset();
    const bool changed = rust_core_set_viewport_width(m_core, width);
    m_rowModel->endFullReset();
    if (changed) {
        emit gridConfigChanged();
    }
}

void BridgeController::setCellSize(int size, int viewportWidth) {
    m_rowModel->beginFullReset();
    const bool changed = rust_core_set_cell_size(m_core, size, viewportWidth);
    m_rowModel->endFullReset();
    if (changed) {
        emit gridConfigChanged();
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

    win->resize(960, 680);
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

    ctrl->openDirectory(root);
    ctrl->setCellSize(180, 800); // 4 columns
    QCoreApplication::processEvents();

    // Rapid resize stress test while async thumbnails decode (verifies zero layout/provider races)
    for (int w : {920, 680, 1180, 760, 820}) {
        win->resize(w, 680);
        QCoreApplication::processEvents();
    }
    {
        QEventLoop waitLoop;
        QTimer::singleShot(35, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();
    }
    ctrl->setCellSize(180, 800);
    QCoreApplication::processEvents();

    if (ctrl->totalPhotos() != 10) return fail("Expected 10 recursive photos");
    if (ctrl->totalSections() != 4) return fail("Expected 4 ls-R sections");
    if (ctrl->columns() != 4) return fail("Expected 4 columns");

    // Verify 2D keyboard navigation across partial rows & section headers
    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_Right);
    if (ctrl->currentIndex() != 1) return fail("Key_Right did not advance to index 1");

    send_key(win, Qt::Key_Down);
    if (ctrl->currentIndex() != 4) return fail("Key_Down did not clamp to partial row index 4");

    send_key(win, Qt::Key_Down);
    if (ctrl->currentIndex() != 6) return fail("Key_Down across section header did not restore preferred col 1 -> index 6");

    send_key(win, Qt::Key_Up);
    send_key(win, Qt::Key_Up);
    if (ctrl->currentIndex() != 1) return fail("Key_Up x2 did not return to index 1");

    // Open photo 0 with Enter, set 200% zoom ('2'), verify persistence across Right x5
    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_Return);
    if (ctrl->viewMode() != QStringLiteral("viewer")) return fail("Enter did not enter viewer mode");

    send_key(win, Qt::Key_2);
    if (ctrl->zoomMode() != QStringLiteral("explicit") || ctrl->zoomPercent() != 200) {
        return fail("Key_2 did not set 200% explicit zoom");
    }

    for (int expected = 1; expected <= 5; ++expected) {
        send_key(win, Qt::Key_Right);
        if (ctrl->currentIndex() != expected) return fail("Viewer Key_Right failed");
        if (ctrl->zoomMode() != QStringLiteral("explicit") || ctrl->zoomPercent() != 200) {
            return fail("Zoom did NOT remain persistent at 200% across photos!");
        }
    }

    // Zoom to 1600% ('9') on photo 0 (strict #FF0000 / #00FFFF 1px checkerboard) & verify zero blur!
    ctrl->selectPhoto(0);
    send_key(win, Qt::Key_9);
    QCoreApplication::processEvents();

    auto *viewerImg = win->findChild<QQuickItem *>(QStringLiteral("viewerPhotoImage"));
    if (!viewerImg) return fail("Could not find viewerPhotoImage QQuickItem");
    if (viewerImg->smooth()) return fail("viewerPhotoImage.smooth MUST be false");
    if (viewerImg->property("mipmap").toBool()) return fail("viewerPhotoImage.mipmap MUST be false");
    if (viewerImg->antialiasing()) return fail("viewerPhotoImage.antialiasing MUST be false");

    const QImage frame = win->grabWindow();
    if (frame.isNull()) return fail("grabWindow returned null image");

    const QPointF sceneOrigin = viewerImg->mapToScene(QPointF(0, 0));
    const int ox = qRound(sceneOrigin.x());
    const int oy = qRound(sceneOrigin.y());
    const int iw = qRound(viewerImg->width());
    const int ih = qRound(viewerImg->height());
    if (iw != 128 || ih != 128) return fail("Expected 8x8 @ 1600% == 128x128 screen size");

    bool sawRed = false;
    bool sawCyan = false;
    for (int sy = oy + 2; sy < oy + ih - 2; ++sy) {
        for (int sx = ox + 2; sx < ox + iw - 2; ++sx) {
            const QColor c = frame.pixelColor(sx, sy);
            const bool isRed = (c.red() == 255 && c.green() == 0 && c.blue() == 0);
            const bool isCyan = (c.red() == 0 && c.green() == 255 && c.blue() == 255);
            if (!isRed && !isCyan) {
                fprintf(stderr, "Blurred pixel (%d,%d,%d) at (%d,%d)!\n", c.red(), c.green(), c.blue(), sx, sy);
                return fail("Detected filtered/antialiased pixel — must be pure nearest-neighbor!");
            }
            sawRed |= isRed;
            sawCyan |= isCyan;
        }
    }
    if (!sawRed || !sawCyan) return fail("Checkerboard colors missing in rendered frame");

    // Escape back to overview, then Alt+Up to ascend to parent directory
    send_key(win, Qt::Key_Escape);
    if (ctrl->viewMode() != QStringLiteral("overview")) return fail("Escape did not return to overview");

    send_key(win, Qt::Key_Up, Qt::AltModifier);
    if (ctrl->totalPhotos() != 11) return fail("Alt+Up did not ascend to outer parent directory");

    printf("SELF-TEST PASSED: ls-R sections, 2D keyboard navigation, Alt+Up, persistent 200%% zoom, and 1600%% zero-blur pixel rendering all verified!\n");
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
    // 1. Initialize KDE Breeze icon theme BEFORE QApplication construction (KF6 requirement)
    KIconTheme::initTheme();

    // 2. Construct QApplication FIRST so all QtGui / KDE kimageformats plugins load cleanly
    QApplication app(argc, argv);
    QImageReader::setAllocationLimit(1024);

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }

    KAboutData about(
        QStringLiteral("photos-overview"),
        QStringLiteral("Photos Overview"),
        QStringLiteral("0.2.1"),
        QStringLiteral("Recursive ls-R folder photo overview & pixel-exact viewer"),
        KAboutLicense::GPL_V3,
        QStringLiteral("Built with Rust, Qt6 QML & KDE Kirigami")
    );
    KAboutData::setApplicationData(about);
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("folder-pictures")));

    // 3. Query supported image formats AFTER QApplication exists, then create AppCore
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

    // 4. Unpack embedded QML modules into an auto-cleaned runtime directory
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

    // IMPORTANT: Construct controller BEFORE engine so engine tears down FIRST!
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
            win->resize(1160, 760);
            QCoreApplication::processEvents();
            QTimer::singleShot(250, [&, outDir]() {
                win->grabWindow().save(outDir + QStringLiteral("/01_overview_kirigami.png"));
                controller.openPhotoAt(0);
                controller.setExplicitZoom(8.0);
                controller.togglePixelGrid();
                QCoreApplication::processEvents();
                QTimer::singleShot(150, [&, outDir]() {
                    win->grabWindow().save(outDir + QStringLiteral("/02_viewer_kirigami.png"));
                    app.exit(0);
                });
            });
        });
    }

    return app.exec();
}
