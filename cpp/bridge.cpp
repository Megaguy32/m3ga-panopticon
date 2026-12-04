#include "bridge.h"
#include "logoparts.h"
#include "bc7.h"
#include "thumbservice.h"
#include "memorypressure.h"
#include "priority.h"
#include "profile.h"
#include "navigation.h"
#include "photogrid.h"
#include "panopticon_core/src/core_api.cxxqt.h"
#include "panopticon_core/src/tree_model.cxxqt.h"
#include "panopticon_core/src/scan_notifier.cxxqt.h"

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
#include <thread>
#include <QWaitCondition>
#include <private/qsgcompressedtexture_p.h>
#include <private/qtexturefiledata_p.h>
#include <rhi/qrhi.h>
#include <unistd.h>
#include <QPainter>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QBuffer>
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
#include <KStandardShortcut>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <KAboutData>
#include <KAboutLicense>
#include <KCoreAddons>
#include "folderwatcher.h"
#include <KIO/ApplicationLauncherJob>
#include <KIO/DeleteOrTrashJob>
#include <KIO/DropJob>
#include <KIO/FileUndoManager>
#include <KIO/CopyJob>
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
#include <KFormat>
#include <QPointer>

// ── Start-up Functions of the Rust Core ──────────────────────────────────────
// Everything else is called through the generated bridge (src/core_api.rs).

extern "C" {
void rust_core_add_ext(void *cfg_ptr, const uint8_t *ptr, size_t len);
void *rust_core_create_from_cfg(void *cfg_ptr);
void rust_core_destroy(void *core_ptr);
}

namespace {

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

// Thumbnails stay decoded for the whole session. Nothing is evicted for leaving the
// view, or for a size limit: only when the machine is short of memory (see
// memorypressure.h) is the least recently used half let go.
// A cached thumbnail: GPU-compressed (BC7, a quarter of the memory, sampled by the GPU
// as it is) when it can be, plain pixels otherwise
struct Thumb {
    QImage image;
    QByteArray bc7;
    QSize size;

    qsizetype bytes() const { return bc7.isEmpty() ? image.sizeInBytes() : bc7.size(); }
    QImage toImage() const { return bc7.isEmpty() ? image : bc7::decode(bc7, size); }
};

struct ThumbLruCache {
    using Key = QPair<QString, int>;
    using ListIt = std::list<std::pair<Key, Thumb>>::iterator;

    QMutex mutex;
    qsizetype bytes = 0;
    qsizetype cap = 0; // 0: kept for the session
    std::list<std::pair<Key, Thumb>> items;
    QHash<Key, ListIt> lookup;

    bool tryGet(const Key &key, Thumb *out) {
        QMutexLocker lock(&mutex);
        auto it = lookup.find(key);
        if (it == lookup.end()) {
            return false;
        }
        items.splice(items.begin(), items, it.value());
        *out = it.value()->second;
        return true;
    }

    void insert(const Key &key, const Thumb &img) {
        QMutexLocker lock(&mutex);
        auto it = lookup.find(key);
        if (it != lookup.end()) {
            bytes += img.bytes() - it.value()->second.bytes();
            it.value()->second = img;
            items.splice(items.begin(), items, it.value());
            return;
        }
        items.emplace_front(key, img);
        lookup.insert(key, items.begin());
        bytes += img.bytes();
        if (memory::low()) {
            trimLocked();
        }
        while (cap > 0 && bytes > cap && items.size() > 1) {
            auto last = std::prev(items.end());
            bytes -= last->second.bytes();
            lookup.remove(last->first);
            items.pop_back();
        }
    }

    // Lets go of the least recently used half when the system is short of memory, or
    // as much as the program is over its budget by
    void trimLocked() {
        const qsizetype shed = memory::low() ? bytes / 2 : qsizetype(memory::excess(true));
        const qsizetype keep = std::max<qsizetype>(0, bytes - shed);
        while (bytes > keep && items.size() > 1) {
            auto last = std::prev(items.end());
            bytes -= last->second.bytes();
            lookup.remove(last->first);
            items.pop_back();
        }
    }

    void trim() {
        QMutexLocker lock(&mutex);
        trimLocked();
    }

    // Whatever size of this file is cached, for use as a drag image.
    QImage any(const QString &path) {
        QMutexLocker lock(&mutex);
        for (const auto &item : items) {
            if (item.first.first == path) {
                return item.second.toImage();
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
    // Qt takes a lock shared by every image reader in the program while it works out a
    // file's format, and that includes reading the file's first bytes: on a slow disk one
    // slow read held up every other decode, and the interface's icons with it. So the file
    // is read first, with no lock held, and the format is worked out from memory.
    QByteArray bytes;
    {
        QFile file(filePath);
        constexpr qint64 kWholeFileLimit = 192ll << 20;
        if (file.size() <= kWholeFileLimit && file.open(QIODevice::ReadOnly)) {
            bytes = file.readAll();
        }
    }
    QBuffer buffer(&bytes);
    QImageReader reader;
    if (bytes.isEmpty()) {
        reader.setFileName(filePath);
    } else {
        buffer.open(QIODevice::ReadOnly);
        reader.setDevice(&buffer);
    }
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

// Compresses what was reduced to thumbnail size (a picture smaller than the thumbnail is
// left alone: the view enlarges those pixel-exactly) and has no transparency
static Thumb make_thumb(const QImage &img, int maxDim) {
    Thumb t;
    const bool reduced = std::max(img.width(), img.height()) >= maxDim - 1 && maxDim >= 128;
    if (!reduced || qEnvironmentVariableIntValue("PANOPTICON_NO_COMPRESSED_THUMBS") > 0) {
        t.image = img;
        return t;
    }
    // A few pixels either way, to whole 4x4 blocks
    const QImage fitted = (img.width() % 4 || img.height() % 4)
        ? img.scaled(bc7::roundTo4(img.width()), bc7::roundTo4(img.height()), Qt::IgnoreAspectRatio,
                     Qt::SmoothTransformation)
        : img;
    if (!bc7::suitable(fitted)) {
        t.image = img;
        return t;
    }
    t.bc7 = bc7::encode(fitted);
    t.size = fitted.size();
    return t;
}

// The sharp version of what is being looked at: scaled from twice the size or more straight
// to the pixels it covers on screen, and not compressed
static Thumb make_sharp(const QString &path, int dim) {
    QImage img = decode_thumbnail(path, dim * 2);
    if (img.width() > dim || img.height() > dim) {
        img = img.scaled(dim, dim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    Thumb t;
    t.image = img;
    return t;
}

// BC7 blocks as a texture; on a GPU without BC7 they are unpacked to plain pixels
class Bc7TextureFactory : public QSGCompressedTextureFactory {
public:
    Bc7TextureFactory(const QByteArray &blocks, QSize size) : QSGCompressedTextureFactory(describe(blocks, size)) {}

    QSGTexture *createTexture(QQuickWindow *window) const override {
        auto *rhi = static_cast<QRhi *>(window->rendererInterface()->getResource(window, QSGRendererInterface::RhiResource));
        if (rhi && !rhi->isTextureFormatSupported(QRhiTexture::BC7)) {
            return window->createTextureFromImage(bc7::decode(m_textureData.data(), m_textureData.size()));
        }
        return QSGCompressedTextureFactory::createTexture(window);
    }

private:
    static QTextureFileData describe(const QByteArray &blocks, QSize size) {
        QTextureFileData d;
        d.setSize(size);
        d.setGLInternalFormat(0x8E8C); // GL_COMPRESSED_RGBA_BPTC_UNORM
        d.setGLBaseInternalFormat(0x1908); // GL_RGBA
        d.setData(blocks);
        d.setNumLevels(1);
        d.setDataOffset(0);
        d.setDataLength(int(blocks.size()));
        d.setLogName("thumbnail");
        return d;
    }
};

class ThumbResponse : public QQuickImageResponse, public QRunnable {
public:
    ThumbResponse(std::shared_ptr<ThumbLruCache> cache, QString path, int maxDim)
        : m_cache(std::move(cache)), m_path(std::move(path)), m_maxDim(maxDim) {
        setAutoDelete(false); // Qt Quick owns the response
    }

    void run() override {
        priority::giveWay(priority::Decoding);
        PANO_PROFILE("thumbnail: read + decode");
        if (!m_cancelled.load() && !m_cache->tryGet({m_path, m_maxDim}, &m_thumb)) {
            m_thumb = make_thumb(decode_thumbnail(m_path, m_maxDim), m_maxDim);
            m_cache->insert({m_path, m_maxDim}, m_thumb);
        }
        emit finished();
    }

    void cancel() override { m_cancelled.store(true); }

    QQuickTextureFactory *textureFactory() const override {
        if (!m_thumb.bc7.isEmpty()) {
            return new Bc7TextureFactory(m_thumb.bc7, m_thumb.size);
        }
        return QQuickTextureFactory::textureFactoryForImage(m_thumb.image);
    }

private:
    std::shared_ptr<ThumbLruCache> m_cache;
    QString m_path;
    int m_maxDim;
    Thumb m_thumb;
    std::atomic<bool> m_cancelled{false};
};

class NearestThumbProvider : public QQuickAsyncImageProvider {
public:
    ~NearestThumbProvider() override { m_pool.clear(); }

    explicit NearestThumbProvider(std::shared_ptr<ThumbLruCache> cache) : m_cache(std::move(cache)) {
        // Decoding must never starve the rendering of frames.
        m_pool.setMaxThreadCount(qMax(2, QThread::idealThreadCount() / 2));
        m_pool.setThreadPriority(QThread::LowPriority);
        m_pool.setObjectName(QStringLiteral("pano-thumbs"));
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

// The grid's route to thumbnails: the same cache and decoders as the image provider, but
// asked for directly, so a card needs no QML image item
class ThumbServiceImpl : public ThumbService {
public:
    ThumbServiceImpl(std::shared_ptr<ThumbLruCache> cache, std::shared_ptr<ThumbLruCache> sharp)
        : m_cache(std::move(cache)), m_sharp(std::move(sharp)) {
        const int workers = qMax(2, QThread::idealThreadCount() / 2);
        m_sharpLimit = workers - 1; // one is always free for what has no picture at all
        for (int i = 0; i < workers; ++i) {
            m_threads.emplace_back([this] { work(); });
        }
    }

    // Quitting does not wait for a backlog nobody will see: what is queued is dropped, and
    // only the decodes already running are finished
    ~ThumbServiceImpl() override {
        {
            QMutexLocker lock(&m_mutex);
            m_stop = true;
            m_view.clear();
            m_background.clear();
        }
        m_wake.wakeAll();
        for (std::thread &t : m_threads) {
            t.join();
        }
    }

    void wantNow(const QVector<Want> &mostUrgentFirst) override {
        QVector<Key> next;
        next.reserve(mostUrgentFirst.size());
        for (const Want &w : mostUrgentFirst) {
            const Key key{w.path, w.maxDim};
            if (!cached(key)) {
                next.append(key);
            }
        }
        {
            QMutexLocker lock(&m_mutex);
            m_view = std::move(next);
        }
        m_wake.wakeAll();
    }

    bool request(const QString &path, int maxDim, int /*priority*/) override {
        const Key key{path, maxDim};
        if (cached(key)) {
            return true;
        }
        {
            QMutexLocker lock(&m_mutex);
            m_background.append(key);
        }
        m_wake.wakeOne();
        return false;
    }

    QSGTexture *makeTexture(const QString &path, int maxDim, QQuickWindow *window, QSize *size) override {
        Thumb t;
        if (!cacheFor({path, maxDim}).tryGet({path, maxDim}, &t)) {
            return nullptr;
        }
        if (!t.bc7.isEmpty()) {
            *size = t.size;
            return Bc7TextureFactory(t.bc7, t.size).createTexture(window);
        }
        *size = t.image.size();
        return window->createTextureFromImage(t.image);
    }

    int pending() const override {
        QMutexLocker lock(&const_cast<ThumbServiceImpl *>(this)->m_mutex);
        return int(m_view.size() + m_background.size() + m_running.size());
    }

private:
    using Key = ThumbLruCache::Key;

    ThumbLruCache &cacheFor(const Key &key) { return key.second < 0 ? *m_sharp : *m_cache; }

    bool cached(const Key &key) {
        ThumbLruCache &cache = cacheFor(key);
        QMutexLocker lock(&cache.mutex);
        return cache.lookup.contains(key);
    }

    // One worker: the view's queue first, the background's only when the view's is empty
    void work() {
        priority::giveWay(priority::Decoding);
        for (;;) {
            Key key;
            {
                QMutexLocker lock(&m_mutex);
                for (;;) {
                    if (m_stop) {
                        return;
                    }
                    bool found = false;
                    for (QVector<Key> *queue : {&m_view, &m_background}) {
                        for (qsizetype i = 0; i < queue->size();) {
                            if (queue->at(i).second < 0 && m_sharpRunning >= m_sharpLimit) {
                                ++i; // left for later
                                continue;
                            }
                            key = queue->takeAt(i);
                            if (!m_running.contains(key) && !cached(key)) {
                                found = true;
                                break;
                            }
                        }
                        if (found) {
                            break;
                        }
                    }
                    if (found) {
                        break;
                    }
                    m_wake.wait(&m_mutex);
                }
                m_running.insert(key);
                m_sharpRunning += key.second < 0;
            }
            if (key.second < 0) {
                PANO_PROFILE("thumbnail: sharp");
                m_sharp->insert(key, make_sharp(key.first, -key.second));
            } else {
                PANO_PROFILE("thumbnail: read + decode");
                m_cache->insert(key, make_thumb(decode_thumbnail(key.first, key.second), key.second));
            }
            {
                QMutexLocker lock(&m_mutex);
                m_running.remove(key);
                if (key.second < 0) {
                    --m_sharpRunning;
                    m_wake.wakeAll();
                }
                if (m_stop) {
                    return;
                }
            }
            QMetaObject::invokeMethod(this, [this, path = key.first] { notifyReady(path); }, Qt::QueuedConnection);
        }
    }

    std::shared_ptr<ThumbLruCache> m_cache;
    std::shared_ptr<ThumbLruCache> m_sharp;
    int m_sharpRunning = 0;
    int m_sharpLimit = 1;
    std::vector<std::thread> m_threads;
    QMutex m_mutex;
    QWaitCondition m_wake;
    QVector<Key> m_view;       // wanted by what is on screen, most urgent first
    QVector<Key> m_background; // prefetch
    QSet<Key> m_running;
    bool m_stop = false;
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
                m_pending.clear(); // a half-typed chord ends here: the keys are the view's again
                m_nav->hideAccelerators();
                m_nav->clearFocus();
                releaseReadOnlyText(static_cast<QMouseEvent *>(event)->position());
                releaseFilter(static_cast<QMouseEvent *>(event)->position());
            } else if (event->type() == QEvent::Wheel) {
                m_nav->hideAccelerators();
            }
        }
        if (event->type() == QEvent::KeyRelease
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Alt) {
            m_nav->altReleased();
        }
        if (event->type() == QEvent::WindowDeactivate) {
            m_pending.clear();
            m_ctrl->panKeyReleased(0); // the releases will go to another window
        }
        if (event->type() == QEvent::KeyRelease && !static_cast<QKeyEvent *>(event)->isAutoRepeat()) {
            m_ctrl->panKeyReleased(static_cast<QKeyEvent *>(event)->key());
        }
        if (event->type() != QEvent::KeyPress) {
            return false;
        }
        auto *ke = static_cast<QKeyEvent *>(event);
        int key = ke->key();
        struct KeyContext {
            BridgeController *ctrl;
            KeyContext(BridgeController *c, int k, bool repeat) : ctrl(c) { ctrl->setKeyContext(k, repeat); }
            ~KeyContext() { ctrl->setKeyContext(0, false); }
        } keyContext(m_ctrl, key, ke->isAutoRepeat());
        // Holding Alt on its own brings up the button accelerators.
        if (key == Qt::Key_Alt) {
            if (!(ke->modifiers() & ~Qt::AltModifier) && !ke->isAutoRepeat()) {
                m_nav->altPressed();
            }
            return false;
        }
        // A key Qt has no name for arrives as 0 (Fn on some laptops, ahead of Home or PgUp).
        // It must not start a chord: an empty sequence is the beginning of every shortcut, and
        // each key after it would be swallowed.
        if (key == 0 || key == Qt::Key_Shift || key == Qt::Key_Control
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
        // The cursor keys move the prime cursor, wherever Tab has left the focus: it hands the
        // keyboard back to the view. Only a slider keeps its arrows.
        if (!m_win->property("modalOpen").toBool() && isCursorKey(key) && !(mods & Qt::AltModifier)
            && !isTyping() && !m_ctrl->treeFocused() && !m_ctrl->aggregatesFocused()) {
            if (m_nav->mainFocused()) {
                m_nav->clearFocus();
            } else {
                const QQuickItem *item = m_nav->focusItem();
                if (item && item->inherits("QQuickSlider")) {
                    return false;
                }
                m_nav->clearFocus();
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
                // The commands keep their keys while typing, except those the text field itself
                // means something by (copy, paste, undo, word and line movement, deleting)
                return isTextEditingKey(key, mods) ? false : dispatchShortcut(key, mods, {});
            }
        }

        // Check if a modal dialog / drawer / context menu is open on rootWin
        if (m_win->property("modalOpen").toBool()) {
            return dispatchShortcut(key, mods, {QStringLiteral("toggle_tree")});
        }

        // The focused aggregates pane owns them as well
        if (m_ctrl->aggregatesFocused() && mods == Qt::NoModifier) {
            switch (key) {
            case Qt::Key_Up:
                m_ctrl->aggregatesMoveBy(-1);
                return true;
            case Qt::Key_Down:
                m_ctrl->aggregatesMoveBy(1);
                return true;
            case Qt::Key_PageUp:
                m_ctrl->aggregatesMoveBy(-10);
                return true;
            case Qt::Key_PageDown:
                m_ctrl->aggregatesMoveBy(10);
                return true;
            case Qt::Key_Home:
                m_ctrl->aggregatesMoveBy(-1000000);
                return true;
            case Qt::Key_End:
                m_ctrl->aggregatesMoveBy(1000000);
                return true;
            case Qt::Key_Return:
            case Qt::Key_Space:
                m_ctrl->aggregateOpenRow(m_ctrl->aggregateCurrent());
                return true;
            case Qt::Key_Left:
            case Qt::Key_Right:
                return true;
            default:
                break;
            }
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
        // Home and End run to the start and end of the row; with Ctrl, of the whole
        // view. Shift extends the selection either way.
        case Qt::Key_Home:
        case Qt::Key_End: {
            const int mode = (mods & Qt::ShiftModifier) ? 2 : 0;
            if (mods & Qt::ControlModifier) {
                key == Qt::Key_Home ? m_ctrl->moveHome(mode) : m_ctrl->moveEnd(mode);
            } else {
                m_ctrl->moveRowEdge(mode, key == Qt::Key_End);
            }
            return true;
        }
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

    // A click anywhere but in the filter field ends the typing there: whatever was clicked,
    // the arrow keys must go to the view afterwards (its own buttons do not take the focus).
    void releaseFilter(const QPointF &scene) {
        QQuickItem *item = m_win->activeFocusItem();
        if (!item || item->objectName() != QStringLiteral("searchField")
            || m_win->property("modalOpen").toBool() || item->contains(item->mapFromScene(scene))) {
            return;
        }
        emit m_ctrl->focusMainRequested();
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
    // Whether a key does something in a text field that a command must not take away. Keys that
    // type (no Ctrl, Alt or Meta, not a function key) are the field's as well.
    static bool isTextEditingKey(int key, Qt::KeyboardModifiers mods) {
        const bool function = key >= Qt::Key_F1 && key <= Qt::Key_F35;
        if (function || key == Qt::Key_Menu) {
            return false;
        }
        if (!(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            return true;
        }
        if (mods & Qt::ControlModifier && !(mods & Qt::AltModifier)) {
            switch (key) {
            case Qt::Key_A: case Qt::Key_C: case Qt::Key_V: case Qt::Key_X: case Qt::Key_Z: case Qt::Key_Y:
            case Qt::Key_Insert: case Qt::Key_Delete: case Qt::Key_Backspace: case Qt::Key_Left:
            case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_Home: case Qt::Key_End:
            case Qt::Key_PageUp: case Qt::Key_PageDown: case Qt::Key_Return: case Qt::Key_Enter:
            case Qt::Key_Space: case Qt::Key_Tab: case Qt::Key_Backtab:
                return true;
            default:
                return false;
            }
        }
        return false;
    }

    // sequences). A non-empty `only` restricts which actions may fire.
    bool dispatchShortcut(int key, Qt::KeyboardModifiers mods, const QStringList &only) {
        const int context = m_ctrl->aggregatesFocused() ? BridgeController::AggregateContext
            : m_ctrl->treeFocused() ? BridgeController::TreeContext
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

// ── Settings ─────────────────────────────────────────────────────────────────

// Preferences; KXmlGui keeps the shortcuts in ~/.config/m3ga-panopticonrc
static QSettings appSettings() {
    return QSettings(QStringLiteral("M3ga"), QStringLiteral("panopticon"));
}

// The app used to be called Photos Overview: its settings and shortcuts are
// taken over once, the first time Panopticon starts
static void adoptOldSettings() {
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const auto adopt = [](const QString &from, const QString &to) {
        if (!QFileInfo::exists(to) && QFileInfo::exists(from)) {
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::copy(from, to);
        }
    };
    adopt(config + QStringLiteral("/KDE/photos-overview.conf"), config + QStringLiteral("/M3ga/panopticon.conf"));
    adopt(config + QStringLiteral("/photos-overviewrc"), config + QStringLiteral("/m3ga-panopticonrc"));
}

// ── BridgeController Implementation ──────────────────────────────────────────

QObject *BridgeController::treeModel() const {
    return m_treeModel;
}

BridgeController *BridgeController::create(QQmlEngine *, QJSEngine *) {
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

BridgeController::BridgeController(
    AppCore *core,
    std::shared_ptr<LastFullImageCache> fullCache,
    std::function<void()> clearThumbsFn,
    std::function<void()> trimThumbsFn,
    std::function<QImage(const QString &)> thumbnailFn,
    QObject *parent
)
    : QObject(parent),
      m_core(core),
      m_treeModel(new FolderTreeModel()),
      m_fullCache(std::move(fullCache)),
      m_clearThumbsFn(std::move(clearThumbsFn)),
      m_trimThumbsFn(std::move(trimThumbsFn)) {
    s_instance = this;
    m_treeModel->setParent(this);
    if (prof::enabled()) {
        connect(qApp, &QCoreApplication::aboutToQuit, [] { prof::report("whole run"); });
    }
    // Load persisted user preferences from QSettings
    QSettings settings = appSettings();
    const bool showBanner = settings.value(QStringLiteral("showClearSelectionBanner"), true).toBool();
    rcore::set_show_clear_banner_setting(*m_core, showBanner);
    rcore::set_search_mode(*m_core, settings.value(QStringLiteral("searchMode"), 0).toInt());

    if (QClipboard *cb = QGuiApplication::clipboard()) {
        connect(cb, &QClipboard::dataChanged, this, &BridgeController::clipboardChanged);
    }

    rcore::set_tree_top_is_fs_root(*m_core, settings.value(QStringLiteral("treeTopIsFsRoot"), false).toBool());

    m_overviewZoom = qBound(0.6, settings.value(QStringLiteral("overviewZoom"), 1.0).toDouble(), 2.5);
    m_treeZoom = qBound(0.6, settings.value(QStringLiteral("treeZoom"), 1.0).toDouble(), 2.5);
    m_dragIncludesFolders = settings.value(QStringLiteral("dragIncludesFolders"), true).toBool();
    rcore::set_cell_size(*m_core, qRound(m_imageSize * m_overviewZoom), 0);

    setupActions();
    m_treeCurrentPath = m_treeModel->pathAt(rcore::tree_current_index(*m_core));

    m_thumbnailFn = std::move(thumbnailFn);
    m_recent = settings.value(QStringLiteral("recentLocations")).toStringList();

    // KDE's file watcher, on a thread of its own
    m_watcher = new FolderWatcher(this);
    m_changeDelay = new QTimer(this);
    m_changeDelay->setSingleShot(true);
    m_changeDelay->setInterval(250);
    connect(m_changeDelay, &QTimer::timeout, this, &BridgeController::applyWatchedChanges);
    auto note = [this](const QString &path, int kind) {
        m_changed.insert(path, kind);
        if (!m_changeDelay->isActive()) {
            m_changeDelay->start();
        }
    };
    connect(m_watcher, &FolderWatcher::changed, this, note);
    connect(this, &BridgeController::rootPathChanged, this, &BridgeController::rememberLocation);

    m_completion = new KUrlCompletion(KUrlCompletion::DirCompletion);
    m_completion->setParent(this);
    m_completion->setCompletionMode(KCompletion::CompletionPopup);
    connect(m_completion, &KCompletion::matches, this, &BridgeController::completionsReady);

    // Scanner threads wake the GUI thread as soon as they have results
    m_scanNotifier = new ScanNotifier();
    m_scanNotifier->setParent(this);
    connect(m_scanNotifier, &ScanNotifier::resultsReady, this, &BridgeController::resultsReady);
    m_collectLater.setSingleShot(true);
    connect(&m_collectLater, &QTimer::timeout, this, &BridgeController::collectListings);
    // Listings may have finished before there was anything to wake
    collectListings();

    syncCurrentPhotoCache(false);
}

// ── Asynchronous Folder Loading ──────────────────────────────────────────────

void BridgeController::watchLoading() {
    // Everything listed gets watched, so that it can be trusted from then on.
    // Watched on the watcher's thread (adding a folder reads the disk)
    if (m_watcher) {
        m_watcher->add(rcore::take_unwatched(*m_core, 4096));
    }
    const bool loading = rcore::is_loading(*m_core);
    if (loading != m_loading) {
        m_loading = loading;
        emit loadingChanged();
    }
}

// Publishes listings that changed underneath the view.
void BridgeController::showDiskChanges() {
    PANO_PROFILE("view: publish changes");
    syncSections();
    {
        PANO_PROFILE("folder panel: sync");
        m_treeModel->sync();
    }
    emit treeStateChanged();
    emit statsChanged();

    const bool hadPhoto = m_cachedIndex >= 0;
    // Arriving files must not end breadcrumb mode.
    const QString pending = m_pendingPath;
    syncCurrentPhotoCache(false);
    setPendingPath(pending);
    if (!hadPhoto && m_cachedIndex >= 0) {
        const rcore::GridRows rows = rcore::current_grid_rows(*m_core);
        if (rows.valid) {
            emit ensureVisibleRequested(rows.list_row, rows.header_row);
        }
    }
    if (rcore::take_rename_shown(*m_core)) {
        syncCurrentPhotoCache(true); // the renamed item has moved: the view goes with it
    }
}

// Listings are taken in as they arrive (cheap); the core decides when the view
// is rebuilt with them (see refresh_due_ms)
void BridgeController::resultsReady() {
    if (m_collectLater.isActive()) {
        return;
    }
    const qint64 since = m_lastCollect.isValid() ? m_lastCollect.elapsed() : 1000;
    if (since >= 50) {
        collectListings();
    } else {
        m_collectLater.start(int(50 - since));
    }
}

void BridgeController::collectListings() {
    m_lastCollect.start();
    {
        PANO_PROFILE("listings: take in");
        rcore::take_listings(*m_core);
    }
    bool rebuilt = false;
    {
        PANO_PROFILE("build: apply result");
        rebuilt = rcore::take_build(*m_core);
    }
    if (rebuilt) {
        showDiskChanges();
    }
    watchLoading();
    // Listings that arrived but are not shown yet: come back when the core is due
    // to show them, even if no further results arrive meanwhile
    const qint64 due = rcore::refresh_due_ms(*m_core);
    if (due >= 0 && (!m_collectLater.isActive() || m_collectLater.remainingTime() > due)) {
        m_collectLater.start(int(std::max<qint64>(due, 1)));
    }
}

void BridgeController::applyWatchedChanges() {
    // What each path is was read on the watcher's thread: asking the disk here, on a slow
    // mount, would hold up the keyboard
    const QHash<QString, int> changed = std::exchange(m_changed, {});
    QHash<QString, bool> directories; // folder -> gone
    bool changedAny = false;
    for (auto it = changed.cbegin(); it != changed.cend(); ++it) {
        const QString &path = it.key();
        const int kind = it.value();
        const QString parent = path.left(std::max<qsizetype>(path.lastIndexOf(QLatin1Char('/')), 1));
        if (kind == FolderWatcher::File) {
            // Rewritten in place: its thumbnail is stale.
            if (m_clearThumbsFn) {
                m_clearThumbsFn();
            }
            changedAny |= rcore::file_changed(*m_core, path);
            directories.insert(parent, false);
        } else {
            directories.insert(path, kind == FolderWatcher::Gone);
            if (kind == FolderWatcher::Gone) {
                directories.insert(parent, false);
            }
        }
    }
    for (auto it = directories.cbegin(); it != directories.cend(); ++it) {
        changedAny |= rcore::directory_changed(*m_core, it.key(), it.value());
        if (it.value()) {
            m_watcher->remove(it.key());
        }
    }
    if (changedAny) {
        showDiskChanges();
    }
    watchLoading();
}

bool BridgeController::inAggregate() const {
    return rcore::in_aggregate(*m_core);
}

void BridgeController::toggleFlattened(const QString &folderPath) {
    const bool changed = rcore::toggle_flattened(*m_core, folderPath);
    syncSections();
    if (changed) {
        emit statsChanged();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::aggregateSelection(bool recursive) {
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    if (!rcore::aggregate_selection(*m_core, recursive)) {
        return;
    }
    syncSections();
    if (wasViewer) {
        emit viewModeChanged();
    }
    // The new one (or the one it already was) is the current row of the aggregates pane
    const qint64 active = rcore::current_aggregate_id(*m_core);
    for (int row = 0, count = rcore::aggregate_count(*m_core); row < count; ++row) {
        if (rcore::aggregate_id(*m_core, row) == active) {
            m_aggCurrent = row;
        }
    }
    emit aggregatesChanged();
    emit aggregatesStateChanged();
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
    m_actions = new KActionCollection(this, QStringLiteral("m3ga-panopticon"));
    m_actions->setComponentDisplayName(QStringLiteral("M3ga Panopticon"));

    auto add = [this](const char *name, const QString &text, const char *icon, int context,
                      const QList<QKeySequence> &keys, std::function<void()> fn) {
        auto *action = new QAction(QIcon::fromTheme(QString::fromLatin1(icon)), text, m_actions);
        action->setData(context);
        m_actions->addAction(QString::fromLatin1(name), action);
        KActionCollection::setDefaultShortcuts(action, keys);
        connect(action, &QAction::triggered, this, std::move(fn));
    };
    auto inViewer = [this]() { return rcore::is_viewer_mode(*m_core); };
    using K = QKeySequence;
    const int any = AnyContext, grid = OverviewContext, view = ViewerContext, mainView = MainContext,
              tree = TreeContext, panes = OverviewContext | TreeContext;

    add("open_folder", QStringLiteral("Open Folder…"), "folder-open", any, {K(Qt::CTRL | Qt::Key_O)},
        [this] { requestOpenFolderDialog(); });
    add("edit_location", QStringLiteral("Edit Location"), "edit-entry", any, {K(Qt::CTRL | Qt::Key_L)},
        [this] { requestFocusPathBar(); });
    add("filter", QStringLiteral("Filter Photos"), "search", grid, {K(Qt::CTRL | Qt::Key_F), K(Qt::Key_Slash)},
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
    add("settings", QStringLiteral("Configure Panopticon…"), "configure", any,
        {K(Qt::CTRL | Qt::Key_Comma)}, [this] { requestOpenSettings(); });
    add("configure_shortcuts", QStringLiteral("Configure Keyboard Shortcuts…"),
        "configure-shortcuts", any, {K(Qt::CTRL | Qt::ALT | Qt::Key_Comma)},
        [this] { configureShortcuts(); });
    add("about", QStringLiteral("About M3ga Panopticon"), "help-about", any, {},
        [this] { emit openAboutRequested(); });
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
    add("expand_selected", QStringLiteral("Expand Selected Folders"), "expand-all", grid,
        {K(Qt::ALT | Qt::SHIFT | Qt::Key_Apostrophe), K(Qt::ALT | Qt::SHIFT | Qt::Key_QuoteDbl)},
        [this] { expandSelected(); });
    add("toggle_selection", QStringLiteral("Toggle Selection of Current Item"), "edit-select", grid,
        {K(Qt::CTRL | Qt::Key_Space)}, [this] { toggleCursorSelection(); });
    add("select_all", QStringLiteral("Select All"), "edit-select-all", grid,
        {K(Qt::CTRL | Qt::Key_A)}, [this] { selectAll(); });
    add("open_menu", QStringLiteral("Open Application Menu"), "application-menu", any,
        {K(Qt::ALT | Qt::Key_M)}, [this] { emit openMenuRequested(); });
    add("toggle_aggregates", QStringLiteral("Show / Focus Aggregates Panel"), "view-list-icons", any,
        {K(Qt::ALT | Qt::Key_F2)}, [this] { toggleAggregatesFocus(); });
    add("focus_main", QStringLiteral("Focus Main View"), "view-grid", any, {K(Qt::ALT | Qt::Key_F3)},
        [this] { focusMainView(); });
    add("resize_mode", QStringLiteral("Pane Resize Mode"), "transform-scale", any,
        {K(Qt::ALT | Qt::Key_Percent)}, [this] { emit resizeModeRequested(true); });
    add("normal_mode", QStringLiteral("Normal Mode"), "dialog-cancel", any,
        {K(Qt::ALT | Qt::Key_Escape)}, [this] { focusMainView(); });
    add("context_menu", QStringLiteral("Open Context Menu"), "application-menu", any,
        {K(Qt::Key_Menu), K(Qt::SHIFT | Qt::Key_F10)}, [this] { requestContextMenu(); });
    add("move_to_trash", QStringLiteral("Move to Trash"), "user-trash", any, {K(Qt::Key_Delete)},
        [this] {
            if (m_aggFocused) {
                aggregateDeleteRow(m_aggCurrent); // an aggregate is only a list: nothing is lost
            } else {
                moveToTrash();
            }
        });
    add("delete", QStringLiteral("Delete"), "edit-delete", any, {K(Qt::SHIFT | Qt::Key_Delete)},
        [this] {
            if (m_aggFocused) {
                aggregateDeleteRow(m_aggCurrent);
            } else {
                deletePermanently();
            }
        });
    add("rename", QStringLiteral("Rename…"), "edit-rename", any, {K(Qt::Key_F2)},
        [this] {
            if (m_aggFocused) {
                aggregateRequestRename();
            } else {
                renameItems();
            }
        });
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
        {K(Qt::Key_Up), K(Qt::SHIFT | Qt::Key_Up), K(Qt::Key_W), K(Qt::Key_K)}, [this] { requestViewerPan(0, 64); });
    add("pan_down", QStringLiteral("Pan Down"), "go-down", view,
        {K(Qt::Key_Down), K(Qt::SHIFT | Qt::Key_Down), K(Qt::Key_S), K(Qt::Key_J)}, [this] { requestViewerPan(0, -64); });
    add("pan_left", QStringLiteral("Pan Left"), "go-previous", view,
        {K(Qt::SHIFT | Qt::Key_Left), K(Qt::Key_A), K(Qt::Key_H)},
        [this] { requestViewerPan(64, 0); });
    add("pan_right", QStringLiteral("Pan Right"), "go-next", view,
        {K(Qt::SHIFT | Qt::Key_Right), K(Qt::Key_D), K(Qt::Key_L)},
        [this] { requestViewerPan(-64, 0); });

    // KDE's Common Actions (System Settings > Shortcuts > Common Actions): where an action is one
    // of the standard ones, the system-wide shortcuts of that action are added to its own, so that
    // what the user has set there applies here too. Shortcuts the program already uses for
    // something else stay with that; so does what the user sets for the program itself.
    using Std = KStandardShortcut::StandardShortcut;
    static const QList<std::pair<const char *, Std>> standard = {
        {"open_folder", KStandardShortcut::Open},       {"filter", KStandardShortcut::Find},
        {"refresh", KStandardShortcut::Reload},         {"fullscreen", KStandardShortcut::FullScreen},
        {"quit", KStandardShortcut::Quit},              {"settings", KStandardShortcut::Preferences},
        {"configure_shortcuts", KStandardShortcut::KeyBindings},
        {"about", KStandardShortcut::AboutApp},         {"go_up", KStandardShortcut::Up},
        {"go_back", KStandardShortcut::Back},           {"go_forward", KStandardShortcut::Forward},
        {"select_all", KStandardShortcut::SelectAll},   {"deselect_all", KStandardShortcut::Deselect},
        {"open_menu", KStandardShortcut::OpenMainMenu}, {"context_menu", KStandardShortcut::OpenContextMenu},
        {"move_to_trash", KStandardShortcut::MoveToTrash}, {"delete", KStandardShortcut::DeleteFile},
        {"rename", KStandardShortcut::RenameFile},      {"new_folder", KStandardShortcut::CreateFolder},
        {"show_hidden", KStandardShortcut::ShowHideHiddenFiles},
        {"undo_file", KStandardShortcut::Undo},         {"redo_selection", KStandardShortcut::Redo},
        {"copy_files", KStandardShortcut::Copy},        {"cut_files", KStandardShortcut::Cut},
        {"paste_files", KStandardShortcut::Paste},      {"zoom_in", KStandardShortcut::ZoomIn},
        {"zoom_out", KStandardShortcut::ZoomOut},       {"zoom_fit", KStandardShortcut::FitToPage},
        {"zoom_100", KStandardShortcut::ActualSize},    {"close_viewer", KStandardShortcut::Close},
    };
    QSet<QKeySequence> used;
    for (const QAction *action : m_actions->actions()) {
        const QList<QKeySequence> keys = action->shortcuts();
        used.unite(QSet<QKeySequence>(keys.begin(), keys.end()));
    }
    for (const auto &[name, id] : standard) {
        QAction *action = m_actions->action(QString::fromLatin1(name));
        if (!action) {
            continue;
        }
        QList<QKeySequence> keys = action->shortcuts();
        for (const QKeySequence &key : KStandardShortcut::shortcut(id)) {
            // (Keys the shortcut editor cannot write out, such as media keys, are left out)
            if (!key.isEmpty() && !key.toString(QKeySequence::PortableText).isEmpty() && !used.contains(key)) {
                keys.append(key);
                used.insert(key);
            }
        }
        KActionCollection::setDefaultShortcuts(action, keys);
    }

    m_actions->readSettings();
}

QString BridgeController::shortcutLabel(const QString &name) const {
    const QAction *action = m_actions->action(name);
    return action ? action->shortcut().toString(QKeySequence::NativeText) : QString();
}

void BridgeController::setNavigator(KeyboardNavigator *navigator) {
    m_navigator = navigator;
}

QVariantMap BridgeController::aboutInfo() const {
    const KAboutData about = KAboutData::applicationData();
    return {
        {QStringLiteral("name"), about.displayName()},
        {QStringLiteral("version"), about.version()},
        {QStringLiteral("description"), about.shortDescription()},
        {QStringLiteral("homepage"), about.homepage()},
        {QStringLiteral("bugs"), about.bugAddress()},
        {QStringLiteral("release"), about.homepage() + QStringLiteral("/releases/tag/v") + about.version()},
        {QStringLiteral("license"), about.licenses().isEmpty() ? QString() : about.licenses().first().name(KAboutLicense::FullName)},
        {QStringLiteral("qt"), QString::fromLatin1(qVersion())},
        {QStringLiteral("frameworks"), KCoreAddons::versionString()},
    };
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
    return rcore::tree_top_is_fs_root(*m_core);
}

void BridgeController::toggleTreeTop() {
    const bool pinned = !treeTopIsFsRoot();
    rcore::set_tree_top_is_fs_root(*m_core, pinned);
    QSettings settings = appSettings();
    settings.setValue(QStringLiteral("treeTopIsFsRoot"), pinned);
    notifyTree();
}

void BridgeController::noteScrollPosition(double y) {
    rcore::set_view_scroll(*m_core, y);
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
    const QString above = rcore::cursor_up(*m_core);
    if (above.isEmpty()) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::raiseTreeTop() {
    if (rcore::tree_raise_top(*m_core)) {
        notifyTree();
    }
}

void BridgeController::lowerTreeTop() {
    if (rcore::tree_lower_top(*m_core)) {
        notifyTree();
    }
}

QString BridgeController::treeCurrentFolder() const {
    return m_treeModel->pathAt(treeCurrentIndex());
}

// ── View Zoom ────────────────────────────────────────────────────────────────

void BridgeController::applyViewZoom(bool tree, double zoom) {
    zoom = qBound(0.6, zoom, 2.5);
    double &current = tree ? m_treeZoom : m_overviewZoom;
    if (qFuzzyCompare(current, zoom)) {
        return;
    }
    current = zoom;
    QSettings settings = appSettings();
    settings.setValue(tree ? QStringLiteral("treeZoom") : QStringLiteral("overviewZoom"), zoom);
    if (!tree) {
        rcore::set_cell_size(*m_core, qRound(m_imageSize * m_overviewZoom), 0);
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
    } else if (rcore::is_viewer_mode(*m_core) && selectedCount() <= 1) {
        closeViewer(); // the one photo on screen is not a selection to drop first
    } else if (rcore::unselect(*m_core)) {
        bumpSelectionAndMinimap();
    } else if (inAggregate()) {
        goBack(); // an aggregate is not the main view
    }
}

QString BridgeController::rootPath() const {
    QString out;
    out = rcore::root_path(*m_core);
    return out;
}

QString BridgeController::rootName() const {
    QString out;
    out = rcore::root_name(*m_core);
    return out;
}

int BridgeController::searchMode() const {
    return rcore::search_mode(*m_core);
}

QString BridgeController::searchError() const {
    return rcore::search_error(*m_core);
}

QString BridgeController::searchQuery() const {
    QString out;
    out = rcore::search_query(*m_core);
    return out;
}

bool BridgeController::canGoUp() const {
    return rcore::can_go_up(*m_core);
}

bool BridgeController::canGoBack() const {
    return rcore::can_go_back(*m_core);
}

bool BridgeController::canGoForward() const {
    return rcore::can_go_forward(*m_core);
}

QVariantList BridgeController::breadcrumbs() const {
    QVariantList list;
    for (const rcore::Crumb &crumb : rcore::breadcrumbs(*m_core)) {
        list.append(QVariantMap{{QStringLiteral("label"), crumb.label}, {QStringLiteral("path"), crumb.path}});
    }
    return list;
}

QString BridgeController::viewMode() const {
    return rcore::is_viewer_mode(*m_core) ? QStringLiteral("viewer") : QStringLiteral("overview");
}

bool BridgeController::recursive() const {
    return rcore::recursive(*m_core);
}

bool BridgeController::showEmptyFolders() const {
    return rcore::show_empty_folders(*m_core);
}

int BridgeController::totalPhotos() const {
    return rcore::total_photos(*m_core);
}

int BridgeController::totalSections() const {
    return rcore::total_sections(*m_core);
}

int BridgeController::cellSize() const {
    return rcore::cell_size(*m_core);
}

int BridgeController::columns() const {
    return rcore::columns(*m_core);
}

int BridgeController::cursorPhotoIndex() const {
    return rcore::cursor_photo_index(*m_core);
}

QString BridgeController::cursorFolderPath() const {
    QString out;
    out = rcore::cursor_folder_path(*m_core);
    return out;
}

int BridgeController::selectedCount() const {
    return rcore::selected_count(*m_core);
}

bool BridgeController::clearedBannerVisible() const {
    return rcore::cleared_banner_visible(*m_core);
}

int BridgeController::clearedSelectionCount() const {
    return rcore::cleared_selection_count(*m_core);
}

bool BridgeController::showClearSelectionBanner() const {
    return rcore::show_clear_banner_setting(*m_core);
}

int BridgeController::treeCurrentIndex() const {
    return rcore::tree_current_index(*m_core);
}

bool BridgeController::hasClipboardFiles() const {
    QStringList paths;
    bool isCut = false;
    return readClipboardFiles(&paths, &isCut) && !paths.isEmpty();
}

QString BridgeController::zoomMode() const {
    return rcore::is_zoom_explicit(*m_core) ? QStringLiteral("explicit") : QStringLiteral("fit");
}

double BridgeController::zoomFactor() const {
    return rcore::zoom_factor(*m_core);
}

int BridgeController::zoomPercent() const {
    return static_cast<int>(std::lround(rcore::zoom_factor(*m_core) * 100.0));
}

double BridgeController::panNormX() const {
    return rcore::pan_norm_x(*m_core);
}

double BridgeController::panNormY() const {
    return rcore::pan_norm_y(*m_core);
}

bool BridgeController::showPixelGrid() const {
    return rcore::show_pixel_grid(*m_core);
}

bool BridgeController::isPhotoSelected(int idx) const {
    return rcore::is_photo_selected(*m_core, idx);
}

bool BridgeController::isFolderSelected(const QString &folderPath) const {
    return rcore::is_folder_selected(*m_core, folderPath);
}

bool BridgeController::isFolderCollapsed(const QString &folderPath) const {
    return rcore::is_folder_collapsed(*m_core, folderPath);
}

bool BridgeController::isFolderFlattened(const QString &folderPath) const {
    return rcore::is_folder_flattened(*m_core, folderPath);
}

// The grid re-reads its sections only when what it shows has changed
void BridgeController::syncSections() {
    const uint64_t signature = rcore::grid_signature(*m_core);
    if (signature != m_sectionsSignature) {
        m_sectionsSignature = signature;
        emit sectionsChanged();
    }
}

void BridgeController::bumpSelectionAndMinimap() {
    rcore::record_selection(*m_core);
    ++m_selectionRevision;
    ++m_minimapRevision;
    emit selectionChanged();
    emit minimapChanged();
}

void BridgeController::syncCurrentPhotoCache(bool emitScroll) {
    setPendingPath(QString());
    if (m_scanNotifier) {
        watchLoading();
    }
    m_cachedIndex = rcore::current_index(*m_core);
    const QString previousUrl = m_curFullUrl;
    m_curName.clear();
    m_curPath.clear();
    m_curRel.clear();
    m_curFolder.clear();
    m_curFullUrl.clear();

    if (m_cachedIndex >= 0) {
        const rcore::PhotoInfo info = rcore::current_photo_info(*m_core);
        m_curName = info.name;
        m_curPath = info.path;
        m_curRel = info.rel_folder;
        m_curFolder = info.folder;
        m_curFullUrl = info.full_url;
    }
    // The file's pixel and byte size are read from disk, so never here: on a
    // worker thread, and only when the photo (or its revision) is another one
    if (m_curFullUrl != previousUrl) {
        m_curSizeText.clear();
        m_curImgWidth = 0;
        m_curImgHeight = 0;
        if (!m_curPath.isEmpty()) {
            readPhotoDetails(m_curPath, m_curFullUrl);
        }
    }

    emit currentIndexChanged();
    bumpSelectionAndMinimap();

    if (emitScroll) {
        const rcore::GridRows rows = rcore::current_grid_rows(*m_core);
        if (rows.valid) {
            emit ensureVisibleRequested(rows.list_row, rows.header_row);
        }
    }
}

void BridgeController::readPhotoDetails(const QString &path, const QString &url) {
    QPointer<BridgeController> self(this);
    QThreadPool::globalInstance()->start([self, path, url] {
        priority::giveWay(priority::Decoding);
        PANO_PROFILE("photo details: read");
        QImageReader reader(path);
        reader.setAutoTransform(true);
        QSize size = reader.size();
        if (size.isValid() && (reader.transformation() & QImageIOHandler::TransformationRotate90)) {
            size.transpose(); // shown rotated a quarter turn
        }
        const QString bytes = KFormat().formatByteSize(double(QFileInfo(path).size()));
        QMetaObject::invokeMethod(qApp, [self, url, size, bytes] {
            // Still the photo it was read for?
            if (!self || self->m_curFullUrl != url) {
                return;
            }
            self->m_curImgWidth = size.isValid() ? size.width() : 0;
            self->m_curImgHeight = size.isValid() ? size.height() : 0;
            self->m_curSizeText = bytes;
            emit self->currentIndexChanged();
        }, Qt::QueuedConnection);
    });
}

// ── Selection & Collapse Slots ───────────────────────────────────────────────

void BridgeController::selectPhoto(int index) {
    rcore::select_photo(*m_core, index);
    syncCurrentPhotoCache(true);
}

void BridgeController::clickPhoto(int index, int mode) {
    if (rcore::click_photo(*m_core, index, mode)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::clickFolder(const QString &folderPath, int mode) {
    const QByteArray utf8 = folderPath.toUtf8();
    if (rcore::click_folder(*m_core, folderPath,
            mode
        )) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::focusPhoto(int index) {
    if (rcore::focus_photo(*m_core, index)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::focusFolder(const QString &folderPath) {
    if (rcore::focus_folder(*m_core, folderPath)) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::togglePhotoSelection(int index) {
    if (rcore::toggle_photo_selection(*m_core, index)) {
        syncCurrentPhotoCache(false);
    }
}

void BridgeController::toggleFolderSelection(const QString &folderPath) {
    const QByteArray utf8 = folderPath.toUtf8();
    if (rcore::toggle_folder_selection(*m_core, folderPath)) {
        syncCurrentPhotoCache(false);
    }
}

void BridgeController::toggleCursorSelection() {
    if (rcore::toggle_cursor_selection(*m_core)) {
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
    } else if (destructive && !rcore::is_viewer_mode(*m_core)) {
        paths = rcore::deletable_paths(*m_core);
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
    rcore::rename_asked(*m_core, m_treeFocused); // what has the focus, under the old names
    auto *dialog = new KIO::RenameFileDialog(items, nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &KIO::RenameFileDialog::renamingFinished, this,
            [this, urls](const QList<QUrl> &renamed) { followRename(urls, renamed); });
    dialog->open();
}

// The focus stays on what was renamed
void BridgeController::followRename(const QList<QUrl> &from, const QList<QUrl> &to) {
    QStringList before;
    QStringList after;
    for (const QUrl &url : from) {
        before.append(url.toLocalFile());
    }
    for (const QUrl &url : to) {
        after.append(url.toLocalFile());
    }
    m_renamedFrom = from;
    m_renamedTo = to;
    rcore::rename_done(*m_core, before, after);
    showDiskChanges();
    watchLoading();
}

void BridgeController::createFolder() {
    QString folder;
    if (m_treeFocused) {
        folder = treeCurrentFolder();
    } else {
        QStringList candidates;
        candidates = rcore::paste_candidates(*m_core);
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
        const auto there = [](const QList<QUrl> &urls) {
            return std::all_of(urls.begin(), urls.end(), [](const QUrl &url) { return QFileInfo::exists(url.toLocalFile()); });
        };
        // Undoing a rename keeps the focus too. Whether that is what gets undone shows
        // when it is done: the old names are back
        if (!m_renamedFrom.isEmpty()) {
            rcore::rename_asked(*m_core, m_treeFocused);
            connect(KIO::FileUndoManager::self(), &KIO::FileUndoManager::undoJobFinished, this,
                    [this, there, from = m_renamedFrom, to = m_renamedTo] {
                        if (there(from) && !there(to)) {
                            followRename(to, from);
                            m_renamedFrom.clear();
                        }
                    },
                    Qt::SingleShotConnection);
        }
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
    return rcore::show_hidden(*m_core);
}

void BridgeController::toggleShowHidden() {
    rcore::toggle_show_hidden(*m_core);
    syncSections();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(false);
}

void BridgeController::deselectAll() {
    if (rcore::unselect(*m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::invertSelection() {
    if (rcore::invert_selection(*m_core)) {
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

void BridgeController::takeKeyboard() {
    emit resizeModeRequested(false);
    setPendingPath(QString());
    emit focusMainRequested(); // drops Tab focus and any text editing
    // After that: a field that loses the keyboard may hand it to its panel
    setTreeFocused(false);
    setAggregatesFocused(false);
}

void BridgeController::focusMainView() {
    takeKeyboard();
    const rcore::GridRows rows = rcore::current_grid_rows(*m_core);
    if (rows.valid) {
        emit ensureVisibleRequested(rows.list_row, rows.header_row);
    }
}

double BridgeController::viewSetting(const QString &name, double fallback) const {
    QSettings settings = appSettings();
    return settings.value(QStringLiteral("view/") + name, fallback).toDouble();
}

void BridgeController::saveViewSetting(const QString &name, double value) {
    QSettings settings = appSettings();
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
    QSettings settings = appSettings();
    settings.setValue(QStringLiteral("recentLocations"), m_recent);
}

void BridgeController::selectAll() {
    if (rcore::select_all(*m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::beginBandSelection() {
    rcore::begin_band(*m_core);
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
    const rust::Slice<const int32_t> slice(covered.data(), covered.size());
    if (rcore::update_band(*m_core, slice, m_dragIncludesFolders ? folders : QStringList(), mode)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::toggleDragIncludesFolders() {
    m_dragIncludesFolders = !m_dragIncludesFolders;
    QSettings settings = appSettings();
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
    rcore::end_band(*m_core, mode, lastIndex);
    syncCurrentPhotoCache(false);
}

void BridgeController::toggleFolderCollapsed(const QString &folderPath) {
    const QByteArray utf8 = folderPath.toUtf8();
    const bool ok = rcore::toggle_folder_collapsed(*m_core, folderPath);
    syncSections();
    if (ok) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::toggleCollapseSelectedOrCurrent() {
    const bool ok = rcore::toggle_collapse_selected_or_current(*m_core);
    syncSections();
    if (ok) {
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::expandSelected() {
    if (rcore::expand_selected_or_current(*m_core)) {
        syncSections();
        syncCurrentPhotoCache(true);
    }
}

void BridgeController::undoSelection() {
    if (rcore::undo_selection(*m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::redoSelection() {
    if (rcore::redo_selection(*m_core)) {
        bumpSelectionAndMinimap();
    }
}

void BridgeController::dismissClearedBanner() {
    rcore::dismiss_cleared_banner(*m_core);
    bumpSelectionAndMinimap();
}

void BridgeController::setShowClearSelectionBanner(bool show) {
    rcore::set_show_clear_banner_setting(*m_core, show);
    QSettings settings = appSettings();
    settings.setValue(QStringLiteral("showClearSelectionBanner"), show);
    emit settingsChanged();
    bumpSelectionAndMinimap();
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
    if (focused && m_aggFocused) {
        m_aggFocused = false;
        emit aggregatesStateChanged();
    }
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

// ── The Aggregates Pane (Alt+F2, the same three states as the folders panel) ─

QVariantList BridgeController::aggregates() const {
    QVariantList list;
    const int count = rcore::aggregate_count(*m_core);
    for (int row = 0; row < count; ++row) {
        list.append(QVariantMap{
            {QStringLiteral("id"), qint64(rcore::aggregate_id(*m_core, row))},
            {QStringLiteral("name"), rcore::aggregate_name(*m_core, row)},
            {QStringLiteral("summary"), rcore::aggregate_summary(*m_core, row)},
            {QStringLiteral("root"), rcore::aggregate_root(*m_core, row)},
            {QStringLiteral("created"), qint64(rcore::aggregate_created_ms(*m_core, row))},
        });
    }
    return list;
}

qint64 BridgeController::activeAggregate() const {
    return rcore::current_aggregate_id(*m_core);
}

void BridgeController::setAggregatesVisible(bool visible) {
    if (m_aggVisible == visible && (visible || !m_aggFocused)) {
        return;
    }
    m_aggVisible = visible;
    if (!visible) {
        m_aggFocused = false;
    }
    emit aggregatesStateChanged();
}

void BridgeController::setAggregatesFocused(bool focused) {
    if (focused) {
        if (!m_aggVisible) {
            m_aggVisible = true;
        }
        if (m_treeFocused) {
            m_treeFocused = false;
            emit treeStateChanged();
        }
    }
    if (m_aggFocused != focused || focused) {
        m_aggFocused = focused;
        emit aggregatesStateChanged();
    }
}

void BridgeController::toggleAggregatesFocus() {
    // Hidden -> shown and focused; shown -> focused; focused -> hidden
    if (!m_aggVisible) {
        setAggregatesFocused(true);
    } else if (!m_aggFocused) {
        setAggregatesFocused(true);
    } else {
        setAggregatesVisible(false);
    }
    if (m_aggFocused && m_navigator) {
        m_navigator->clearFocus();
    }
}

void BridgeController::aggregatesMoveBy(int delta) {
    const int count = rcore::aggregate_count(*m_core);
    if (count <= 0) {
        return;
    }
    aggregateSelectRow(qBound(0, m_aggCurrent + delta, count - 1));
}

void BridgeController::aggregateSelectRow(int row) {
    const int count = rcore::aggregate_count(*m_core);
    row = qBound(0, row, qMax(0, count - 1));
    if (row != m_aggCurrent) {
        m_aggCurrent = row;
        emit aggregatesStateChanged();
    }
}

void BridgeController::aggregateOpenRow(int row) {
    const qint64 id = rcore::aggregate_id(*m_core, row);
    if (id < 0) {
        return;
    }
    m_aggCurrent = row;
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    if (!rcore::open_aggregate(*m_core, id)) {
        emit statusToastRequested(QStringLiteral("That aggregate's folder is no longer there"));
        return;
    }
    syncSections();
    if (wasViewer) {
        emit viewModeChanged();
    }
    emit rootPathChanged();
    emit statsChanged();
    emit aggregatesStateChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

void BridgeController::aggregateRenameRow(int row, const QString &name) {
    const qint64 id = rcore::aggregate_id(*m_core, row);
    if (id >= 0 && rcore::rename_aggregate(*m_core, id, name)) {
        emit aggregatesChanged();
    }
}

void BridgeController::aggregateDeleteRow(int row) {
    const qint64 id = rcore::aggregate_id(*m_core, row);
    if (id >= 0 && rcore::delete_aggregate(*m_core, id)) {
        m_aggCurrent = qBound(0, m_aggCurrent, qMax(0, rcore::aggregate_count(*m_core) - 1));
        emit aggregatesChanged();
        emit aggregatesStateChanged();
        emit rootPathChanged(); // what is on show may have been the one
    }
}

void BridgeController::aggregateRequestRename() {
    if (rcore::aggregate_count(*m_core) > 0) {
        emit aggregateRenameRequested(m_aggCurrent);
    }
}

// Publishes core tree changes; scrolls the view only when the current entry moved.
void BridgeController::notifyTree() {
    setPendingPath(QString());
    m_treeModel->sync();
    watchLoading();
    emit treeStateChanged();
    const int row = treeCurrentIndex();
    const QString path = m_treeModel->pathAt(row);
    if (path != m_treeCurrentPath) {
        m_treeCurrentPath = path;
        emit treeRevealRequested(row);
    }
}

void BridgeController::treeMoveUp() {
    if (rcore::tree_move_up(*m_core)) {
        notifyTree();
    }
}

void BridgeController::treeMoveDown() {
    if (rcore::tree_move_down(*m_core)) {
        notifyTree();
    }
}

void BridgeController::treeMoveBy(int delta) {
    const int count = m_treeModel->rowCount({});
    if (count <= 0) {
        return;
    }
    treeSelectRow(qBound(0, treeCurrentIndex() + delta, count - 1));
}

void BridgeController::treeExpandOrEnter() {
    if (rcore::tree_expand_or_enter(*m_core)) {
        notifyTree();
    }
}

void BridgeController::treeCollapseOrParent() {
    if (rcore::tree_collapse_or_parent(*m_core)) {
        notifyTree();
    }
}

void BridgeController::treeSelectRow(int row) {
    if (rcore::tree_select_row(*m_core, row)) {
        notifyTree();
    }
}

void BridgeController::treeToggleExpand(int row) {
    if (rcore::tree_toggle_expand(*m_core, row)) {
        notifyTree();
    }
}

// Runs a tree navigation that may scroll the overview or change the prime folder.
void BridgeController::treeNavigate(const std::function<rcore::TreeActivation()> &call) {
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    const rcore::TreeActivation activation = call();
    const int result = activation.code;
    const int scrolledRow = activation.scrolled_row;
    syncSections();

    const bool isViewer = rcore::is_viewer_mode(*m_core);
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
    treeNavigate([this, row] { return rcore::tree_click_row(*m_core, row); });
}

void BridgeController::treeActivateRow(int row) {
    // Entering hands the keyboard to the folder in the main view, so that the
    // next Enter opens it there and makes it the prime folder
    bool shown = false;
    treeNavigate([this, row, &shown] {
        const rcore::TreeActivation activation = rcore::tree_activate_row(*m_core, row);
        shown = activation.code == 1 || activation.code == 2;
        return activation;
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
    if (rcore::is_viewer_mode(*m_core)) {
        if (!m_curPath.isEmpty()) {
            paths.append(m_curPath);
        }
    } else {
        paths = rcore::selected_paths(*m_core);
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
    candidates = rcore::paste_candidates(*m_core);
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

// Copies or moves through KIO, as Dolphin does: KDE's conflict dialog (rename,
// overwrite, skip), progress in Plasma's job tracker, Undo, and remote places.
// The folder watcher shows the result as the files arrive.
void BridgeController::executePasteToTargets(
    const QStringList &srcPaths,
    const QStringList &destDirs,
    bool isCut
) {
    if (srcPaths.isEmpty() || destDirs.isEmpty()) {
        return;
    }
    QList<QUrl> sources;
    for (const QString &path : srcPaths) {
        // Moving a file to the folder it is already in does nothing
        if (!(isCut && destDirs.size() == 1 && QFileInfo(path).absolutePath() == QDir(destDirs.first()).absolutePath())) {
            sources.append(QUrl::fromLocalFile(path));
        }
    }
    if (sources.isEmpty()) {
        return;
    }
    const QString destLabel = destDirs.size() == 1 ? QFileInfo(destDirs.first()).fileName()
                                                   : QStringLiteral("%1 folders").arg(destDirs.size());
    for (const QString &dest : destDirs) {
        KIO::CopyJob *job = isCut ? KIO::move(sources, QUrl::fromLocalFile(dest))
                                  : KIO::copy(sources, QUrl::fromLocalFile(dest));
        KIO::FileUndoManager::self()->recordCopyJob(job);
        job->setUiDelegate(KIO::createDefaultJobUiDelegate(KJobUiDelegate::AutoHandlingEnabled, nullptr));
        connect(job, &KJob::result, this, [this, isCut, count = sources.size(), destLabel](KJob *finished) {
            if (finished->error()) {
                if (finished->error() != KJob::KilledJobError) {
                    emit statusToastRequested(finished->errorString());
                }
                return;
            }
            if (m_clearThumbsFn) {
                m_clearThumbsFn(); // overwritten files must be read again
            }
            if (isCut) {
                if (QClipboard *cb = QGuiApplication::clipboard()) {
                    cb->clear();
                }
                emit clipboardChanged();
            }
            emit pasteFinished();
            emit statusToastRequested(QStringLiteral("%1 %2 item%3 into %4")
                                          .arg(isCut ? QStringLiteral("Moved") : QStringLiteral("Pasted"))
                                          .arg(count)
                                          .arg(count == 1 ? QString() : QStringLiteral("s"))
                                          .arg(destLabel));
        });
    }
}

// ── Navigation & View Mode Slots ─────────────────────────────────────────────

void BridgeController::openPhotoAt(int index) {
    const bool modeChanged = rcore::open_photo_at(*m_core, index);
    syncCurrentPhotoCache(true);
    if (modeChanged) {
        emit viewModeChanged();
    }
}

void BridgeController::openSelectedPhoto() {
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    const QString prevRoot = rootPath();
    const bool changed = rcore::open_selected_photo(*m_core);
    syncSections();

    if (changed) {
        notifyTree();
        if (rcore::is_viewer_mode(*m_core) != wasViewer) {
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
    if (rcore::close_viewer(*m_core)) {
        emit viewModeChanged();
        const rcore::GridRows rows = rcore::current_grid_rows(*m_core);
        if (rows.valid) {
            emit ensureVisibleRequested(rows.list_row, rows.header_row);
        }
    }
}

void BridgeController::toggleViewMode() {
    if (rcore::is_viewer_mode(*m_core)) {
        closeViewer();
    } else {
        openSelectedPhoto();
    }
}

// The keyboard has precedence over the camera: wherever it was steered, a cursor
// key brings it back to the prime focus, also at the ends where nothing moves
void BridgeController::cursorKeyDone(bool moved) {
    if (moved) {
        syncCurrentPhotoCache(true);
        return;
    }
    const rcore::GridRows rows = rcore::current_grid_rows(*m_core);
    if (rows.valid && !rcore::is_viewer_mode(*m_core)) {
        emit ensureVisibleRequested(rows.list_row, rows.header_row);
    }
}

void BridgeController::moveLeft(int mode) {
    cursorKeyDone(rcore::move_left(*m_core, mode));
}

void BridgeController::moveRight(int mode) {
    cursorKeyDone(rcore::move_right(*m_core, mode));
}

void BridgeController::moveUp(int mode) {
    cursorKeyDone(rcore::move_up(*m_core, mode));
}

void BridgeController::moveDown(int mode) {
    cursorKeyDone(rcore::move_down(*m_core, mode));
}

void BridgeController::movePageUp(int mode) {
    emit pageRequested(-1, mode);
}

void BridgeController::movePageDown(int mode) {
    emit pageRequested(1, mode);
}

void BridgeController::jumpRows(int delta, int mode) {
    cursorKeyDone(rcore::jump_rows(*m_core, delta, mode));
}

void BridgeController::moveHome(int mode) {
    cursorKeyDone(rcore::move_home(*m_core, mode));
}

void BridgeController::moveRowEdge(int mode, bool end) {
    cursorKeyDone(rcore::move_row_edge(*m_core, mode, end));
}

void BridgeController::moveEnd(int mode) {
    cursorKeyDone(rcore::move_end(*m_core, mode));
}

// Alt+Up in the main view: the parent becomes the prime folder.
void BridgeController::goUpDirectory() {
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    const bool ok = rcore::go_up_directory(*m_core);
    syncSections();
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
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    const bool ok = rcore::enter_subfolder(*m_core);
    syncSections();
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
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    const bool ok = rcore::open_directory(*m_core, local);
    syncSections();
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
    const bool wasViewer = rcore::is_viewer_mode(*m_core);
    const bool ok = forward ? rcore::go_forward(*m_core) : rcore::go_back(*m_core);
    syncSections();
    if (!ok) {
        return;
    }
    if (wasViewer) {
        emit viewModeChanged();
    }
    emit rootPathChanged();
    emit statsChanged();
    notifyTree();
    const double scroll = rcore::take_restore_scroll(*m_core);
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
    rcore::refresh(*m_core);
    syncSections();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(false); // stay where the user is
}

void BridgeController::toggleRecursive() {
    rcore::toggle_recursive(*m_core);
    syncSections();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

void BridgeController::toggleShowEmptyFolders() {
    rcore::toggle_empty_folders(*m_core);
    syncSections();
    emit statsChanged();
    notifyTree();
    syncCurrentPhotoCache(true);
}

// A changed filter is built on a worker (a big tree takes seconds): the view keeps what it
// has, and the keyboard keeps working, until the result arrives and is shown by collectListings
void BridgeController::setSearchQuery(const QString &query) {
    rcore::set_search_query(*m_core, query);
    emit statsChanged(); // the text, and whether it is a valid pattern, show at once
    collectListings();
}

void BridgeController::setSearchMode(int mode) {
    rcore::set_search_mode(*m_core, mode);
    QSettings settings = appSettings();
    settings.setValue(QStringLiteral("searchMode"), rcore::search_mode(*m_core));
    emit statsChanged();
    collectListings();
}

void BridgeController::setViewportWidth(int width) {
    if (width <= 0) {
        return;
    }
    m_viewportWidth = width;
    if (rcore::columns(*m_core) == qMax(1, (width - 84) / (rcore::cell_size(*m_core) + 10))) {
        return;
    }
    const bool changed = rcore::set_viewport_width(*m_core, width);
    syncSections();
    if (changed) {
        emit gridConfigChanged();
        ++m_minimapRevision;
        emit minimapChanged();
    }
}

bool BridgeController::resizeCells(int viewportWidth) {
    const bool changed =
        rcore::set_cell_size(*m_core, qRound(m_imageSize * m_overviewZoom), viewportWidth);
    syncSections();
    if (changed) {
        emit gridConfigChanged();
    }
    ++m_minimapRevision;
    emit minimapChanged();
    return changed;
}

void BridgeController::setColumns(int columns) {
    if (rcore::set_columns(*m_core, columns)) {
        syncSections();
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
    rcore::set_zoom_raw(*m_core, factor);
    emit zoomChanged();
}

void BridgeController::resetZoomToFit() {
    rcore::reset_zoom_to_fit(*m_core);
    emit zoomChanged();
    emit panChanged();
}

void BridgeController::setExplicitZoom(double factor) {
    rcore::set_explicit_zoom(*m_core, factor);
    emit zoomChanged();
}

void BridgeController::stepZoom(double currentEffectiveScale, double multiplier) {
    rcore::step_zoom(*m_core, currentEffectiveScale, multiplier);
    emit zoomChanged();
}

void BridgeController::setPanNorm(double normX, double normY) {
    if (rcore::set_pan_norm(*m_core, normX, normY)) {
        emit panChanged();
    }
}

void BridgeController::togglePixelGrid() {
    rcore::toggle_pixel_grid(*m_core);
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
    if (m_ctxKey != 0) {
        emit viewerPanKey(dxScreen, dyScreen, m_ctxKey); // a held key: the view moves while it is down
    } else {
        emit viewerPanRequested(dxScreen, dyScreen);
    }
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

    // The About window's animation names the icon's parts by number: the icon must still have as many
    if (LogoPartsProvider().requestImage(QStringLiteral("55/0"), nullptr, QSize(64, 64)).isNull()) {
        return fail("The icon no longer has the 55 parts the About animation (qml/AssemblingLogo.qml) is written for");
    }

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

    // A key without a name (Fn on some laptops, sent ahead of Home or PgUp) must not swallow the keyboard
    ctrl->selectPhoto(0);
    for (const Qt::KeyboardModifiers mods : {Qt::KeyboardModifiers(Qt::NoModifier), Qt::KeyboardModifiers(Qt::ControlModifier)}) {
        send_key(win, Qt::Key(0), mods);
    }
    send_key(win, Qt::Key_Right);
    if (ctrl->cursorPhotoIndex() != 1) return fail("An unnamed key (Fn) must not swallow the keys after it");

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
        return qobject_cast<FolderTreeModel *>(ctrl->treeModel())->pathAt(ctrl->treeCurrentIndex());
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
        return qobject_cast<FolderTreeModel *>(ctrl->treeModel())->pathAt(0);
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

    // The aggregates pane has the same three states
    ctrl->toggleAggregatesFocus();
    if (!ctrl->aggregatesVisible() || !ctrl->aggregatesFocused()) return fail("Alt+F2 from hidden must show & focus the aggregates");
    ctrl->setAggregatesFocused(false);
    if (!ctrl->aggregatesVisible() || ctrl->aggregatesFocused()) return fail("The aggregates pane should stay visible when unfocused");
    ctrl->toggleAggregatesFocus();
    if (!ctrl->aggregatesFocused()) return fail("Alt+F2 from shown+unfocused must focus the aggregates");
    ctrl->toggleAggregatesFocus();
    if (ctrl->aggregatesVisible() || ctrl->aggregatesFocused()) return fail("Alt+F2 from focused must hide the aggregates");

    // Custom shortcuts: any number, defaults switchable, conflicts reassigned
    const QString refreshName = QStringLiteral("refresh");
    QAction *refreshAction = ctrl->actionCollection()->action(refreshName);
    const QList<QKeySequence> defaultShortcuts = refreshAction->shortcuts(); // F5, and KDE's other Reload keys
    ctrl->addShortcut(refreshName, QKeySequence(Qt::Key_X));
    ctrl->addShortcut(refreshName, QKeySequence(Qt::Key_Y));
    ctrl->addShortcut(refreshName, QKeySequence(Qt::Key_R));
    for (const QKeySequence &key : defaultShortcuts) {
        ctrl->setDefaultShortcutEnabled(refreshName, key.toString(QKeySequence::PortableText), false);
    }
    if (refreshAction->shortcuts().size() != 3) return fail("Expected three custom shortcuts");
    if (!ctrl->shortcutLabel(QStringLiteral("toggle_recursive")).isEmpty()) {
        return fail("A reassigned shortcut should leave its old action");
    }
    ctrl->resetAllShortcuts();
    if (refreshAction->shortcuts() != defaultShortcuts) {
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
    // The copy is a KIO job: wait for it
    for (int i = 0; i < 100 && !QFileInfo::exists(destSprites + QStringLiteral("/root_01.png")); ++i) {
        QEventLoop wait;
        QTimer::singleShot(50, &wait, &QEventLoop::quit);
        wait.exec();
    }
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
        QStringLiteral("m3ga-panopticon"),
        QStringLiteral("M3ga Panopticon"),
        QStringLiteral(PANOPTICON_VERSION),
        QStringLiteral("Recursive ls-R folder photo overview & pixel-exact viewer"),
        KAboutLicense::GPL_V3,
        QStringLiteral("Built with Rust, Qt6 QML & KDE Kirigami")
    );
    about.setHomepage(QStringLiteral("https://github.com/Megaguy32/m3ga-panopticon"));
    about.setBugAddress("https://github.com/Megaguy32/m3ga-panopticon/issues");
    about.setDesktopFileName(QStringLiteral("io.github.megaguy32.panopticon"));
    KAboutData::setApplicationData(about);
    if (!self_test_mode) {
        adoptOldSettings();
    }
    // The installed icon, or the one built into the program when it runs from a build folder
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("io.github.megaguy32.panopticon"),
                                       QIcon(QStringLiteral(":/icons/io.github.megaguy32.panopticon.svg"))));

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

    auto thumbCache = std::make_shared<ThumbLruCache>();
    auto sharpCache = std::make_shared<ThumbLruCache>();
    sharpCache->cap = qsizetype(128) << 20; // several screens of them
    auto fullCache = std::make_shared<LastFullImageCache>();

    BridgeController controller(
        core, fullCache,
        [thumbCache, sharpCache]() {
            thumbCache->clear();
            sharpCache->clear();
        },
        [thumbCache, sharpCache]() {
            thumbCache->trim();
            sharpCache->trim();
        },
        [thumbCache](const QString &path) { return thumbCache->any(path); }
    );

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("thumb"), new NearestThumbProvider(thumbCache));
    ThumbServiceImpl thumbService(thumbCache, sharpCache);
    controller.setThumbService(&thumbService);
    engine.addImageProvider(QStringLiteral("full"), new ExactFullProvider(fullCache));
    engine.addImageProvider(QStringLiteral("logo"), new LogoPartsProvider);
    // QML reaches the controller and the navigator as the AppController and KeyNav singletons
    KeyboardNavigator navigator(&controller);
    controller.setNavigator(&navigator);
    // The navigator needs the window, which only exists once the QML has loaded.

    engine.loadFromModule("io.github.megaguy32.panopticon", "Main");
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
    navigator.setWindow(win);
    QObject::connect(&controller, &BridgeController::focusMainRequested, &navigator, [&] {
        navigator.focusMain();
    });
    // The self-test expects folders to be listed by the time a call returns.
    if (self_test_mode) {
        rcore::set_blocking(*core, true);
    }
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
