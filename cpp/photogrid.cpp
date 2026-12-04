#include "photogrid.h"
#include "cardlayer.h"
#include "memorypressure.h"
#include "thumbservice.h"
#include "profile.h"

#include <malloc.h>

#include <algorithm>

#include <QFontDatabase>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QStyleHints>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "bridge.h"
#include "panopticon_core/src/core_api.cxxqt.h"

namespace {

const qreal kZoomLadder[] = {0.6, 0.7, 0.8, 0.9, 1.0, 1.1, 1.25, 1.4, 1.6, 1.8, 2.0, 2.25, 2.5};
const int kImageLadder[] = {18,  27,  36,  54,  72,  90,  108, 126, 144, 162, 180,
                            207, 234, 270, 315, 360, 450, 540, 630, 720, 810, 900};
constexpr qreal kMinZoom = 0.6;
constexpr qreal kMaxZoom = 2.5;
constexpr qreal kMinFactor = 18.0 / 180.0;
constexpr qreal kMaxFactor = 900.0 / 180.0;
// Items are kept this far beyond the visible area, so that scrolling a little
// never has to create or fill one in the frame it becomes visible
constexpr qreal kMargin = 300;
constexpr int kThumbsPerFrame = 16;
constexpr int kStillMs = 150; // not moved for this long: the view is being looked at

template <typename T, size_t N>
T nearestOf(const T (&ladder)[N], qreal value) {
    T best = ladder[0];
    for (T step : ladder) {
        if (std::abs(std::log(step / value)) < std::abs(std::log(best / value))) {
            best = step;
        }
    }
    return best;
}

int bandModeFor(Qt::KeyboardModifiers mods) {
    return (mods & Qt::ControlModifier) ? 2 : ((mods & Qt::ShiftModifier) ? 1 : 0);
}

int clickModeFor(int mods) {
    return (mods & Qt::ControlModifier) ? 1 : ((mods & Qt::ShiftModifier) ? 2 : 0);
}

} // namespace

// ── Setup ────────────────────────────────────────────────────────────────────

PhotoGrid::PhotoGrid(QQuickItem *parent) : QQuickItem(parent) {
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setFlag(ItemHasContents); // the cards are drawn into the scene graph, see cardlayer.h
    setFiltersChildMouseEvents(true);
    m_content = new QQuickItem(this);
    m_clock.start();
    m_still.setSingleShot(true);
    m_still.setTimerType(Qt::PreciseTimer); // a coarse one fires early, before the view counts as still
    connect(&m_still, &QTimer::timeout, this, [this] { update(); });
    m_wheelSettle.setSingleShot(true);
    m_wheelSettle.setInterval(160);
    connect(&m_wheelSettle, &QTimer::timeout, this, &PhotoGrid::finishZoom);
    m_memoryWatch.setInterval(1000);
    connect(&m_memoryWatch, &QTimer::timeout, this, &PhotoGrid::relieveMemory);
    m_memoryWatch.start();
    connect(this, &PhotoGrid::colorsChanged, this, [this] { update(); });
    m_rest = m_m = metricsFor(1, 1, 0);
}

void PhotoGrid::relieveMemory() {
    if (!m_ctrl || (!memory::low() && memory::excess(true) == 0)) {
        return;
    }
    PANO_PROFILE("grid: release thumbnails (memory short or over budget)");
    m_ctrl->trimThumbnailCache(); // the cache lets go of its least recently used, as many as it must
    m_releaseFar = true;          // and the cards of what is far from the view
    update();
    malloc_trim(0);
}

PhotoGrid::~PhotoGrid() = default;

BridgeController *PhotoGrid::bridge() const {
    return m_ctrl;
}

QObject *PhotoGrid::controller() const {
    return m_ctrl;
}

void PhotoGrid::setController(QObject *object) {
    auto *ctrl = qobject_cast<BridgeController *>(object);
    if (ctrl == m_ctrl) {
        return;
    }
    if (m_ctrl) {
        disconnect(m_ctrl, nullptr, this, nullptr);
    }
    m_ctrl = ctrl;
    emit controllerChanged();
    if (!ctrl) {
        return;
    }
    connect(ctrl, &BridgeController::sectionsChanged, this, &PhotoGrid::reloadLater);
    // A thumbnail that has been decoded is drawn in the next frame
    if (ThumbService *thumbs = ctrl->thumbService()) {
        connect(thumbs, &ThumbService::ready, this, [this] { update(); });
    }

    connect(ctrl, &BridgeController::selectionChanged, this, [this] {
        refreshStates();
        placeOverlays();
    });
    connect(ctrl, &BridgeController::minimapChanged, this, &PhotoGrid::selectionStateChanged);
    connect(ctrl, &BridgeController::ensureVisibleRequested, this, [this] { showCursor(); });
    connect(ctrl, &BridgeController::pageRequested, this, &PhotoGrid::page);
    connect(ctrl, &BridgeController::scrollToRowAtTopRequested, this, [this](int row) {
        if (m_stale && !resizing()) {
            reload();
        }
        if (m_needLayout) {
            layout();
        }
        const QString path = rcore::grid_row_folder(*m_ctrl->core(), row);
        const QRectF area = sectionRect(path);
        if (!area.isNull()) {
            smoothTo(area.y());
        }
    });
    connect(ctrl, &BridgeController::adjustCellSizeRequested, this, [this](int delta) {
        const int now = m_ctrl->imageSize();
        int next = -1;
        for (int step : kImageLadder) {
            if (delta > 0 && step > now) {
                next = step;
                break;
            }
            if (delta < 0 && step < now) {
                next = step;
            }
        }
        if (next > 0) {
            m_ctrl->setCellSize(next, 0);
        }
    });
    connect(ctrl, &BridgeController::viewZoomChanged, this, [this] {
        const qreal target = m_ctrl->overviewZoom();
        if (m_gesture || std::abs(m_zoom - target) < 0.001
            || (m_zoomAnim.running && m_zoomAnim.to == target)) {
            return;
        }
        startAnim(m_zoomAnim, m_zoom, target);
    });
    connect(ctrl, &BridgeController::gridConfigChanged, this, [this] {
        const qreal target = m_ctrl->imageSize() / 180.0;
        if (m_gesture || std::abs(m_factor - target) < 0.001
            || (m_factorAnim.running && m_factorAnim.to == target)) {
            return;
        }
        startAnim(m_factorAnim, m_factor, target);
    });
    connect(ctrl, &BridgeController::restoreScrollRequested, this, [this](double y) {
        QTimer::singleShot(0, this, [this, y] {
            if (m_needLayout) {
                layout();
            }
            jumpTo(y);
        });
    });
    connect(ctrl, &BridgeController::rootPathChanged, this, [this] {
        stopMotion();
        m_carryViewY = m_cursorViewY; // the focused item stays where the eye last found it
        reload();
        m_position = 0;
        m_content->setY(0);
        emit positionChanged();
    });

    m_zoom = m_restZoom = ctrl->overviewZoom();
    m_factor = m_restFactor = ctrl->imageSize() / 180.0;
    setRest();
    emit zoomChanged();
    reload();
}

// ── Sizes ────────────────────────────────────────────────────────────────────

PhotoGrid::Metrics PhotoGrid::metricsFor(qreal zoom, qreal factor, qreal width) const {
    Metrics m;
    m.zoom = zoom;
    m.cell = 180 * factor * zoom;
    m.cardSize = qRound(m.cell);
    // Captions fade away on cards too small to hold them
    m.captionRoom = std::clamp((m.cell - 50) / 50, 0.0, 1.0);
    m.captionHeight = qRound(m_gridUnit * 1.6 * zoom * m.captionRoom);
    m.cardPadding = qRound(std::min((m_smallSpacing + 1) * zoom, m.cell * 0.03));
    m.gap = std::clamp(m.cell * 0.07, 2.0, 10.0);
    m.cardHeight = m.cardSize + m.captionHeight;
    m.rowHeight = m.cardHeight + qRound(m_gridUnit * 0.2 * zoom) + qRound(m_mediumSpacing);
    m.headerCardHeight = qRound(m_gridUnit * 2.8 * zoom);
    m.chipRowHeight = qRound(m_gridUnit * 2.2 * zoom);
    m.columns = std::max(1, int(std::floor((width + m.gap) / (m.cell + m.gap))));
    return m;
}

qreal PhotoGrid::headerSpace(int sectionIndex, qreal zoom) const {
    return qRound((sectionIndex > 0 ? m_largeSpacing * 1.5 : m_smallSpacing) * zoom);
}

void PhotoGrid::setZoom(qreal zoom) {
    zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    if (zoom == m_zoom) {
        return;
    }
    m_zoom = zoom;
    if (!resizing()) {
        setRest();
    }
    m_needLayout = true;
    polish();
    emit zoomChanged();
}

void PhotoGrid::setImageFactor(qreal factor) {
    factor = std::clamp(factor, kMinFactor, kMaxFactor);
    if (factor == m_factor) {
        return;
    }
    m_factor = factor;
    if (!resizing()) {
        setRest();
    }
    m_needLayout = true;
    polish();
    emit zoomChanged();
}

// The sizes the delegates lay themselves out with; also the thumbnail size, the
// smallest that still covers a card (less to decode and upload while scrolling)
void PhotoGrid::setRest() {
    m_restZoom = m_zoom;
    m_restFactor = m_factor;
    m_rest = metricsFor(m_restZoom, m_restFactor, width());
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const qreal pixels = m_rest.cell * dpr;
    m_thumbSize = pixels <= 128 ? 128 : pixels <= 256 ? 256 : pixels <= 512 ? 512 : pixels <= 768 ? 768 : 1536;
    emit restChanged();
}

void PhotoGrid::updateResizing() {
    const bool now = resizing();
    if (now == m_wasResizing) {
        return;
    }
    m_wasResizing = now;
    emit resizingChanged();
    if (!now) {
        // Settled: lay everything out at its real size, sharp again
        m_gestureAnchorY = -1;
        setRest();
        if (m_stale) {
            reload();
        }
        m_needLayout = true;
        polish();
    }
}

void PhotoGrid::startGesture(qreal anchorY) {
    m_zoomAnim.running = false;
    m_factorAnim.running = false;
    m_gesture = true;
    m_gestureAnchorY = anchorY;
    stopMotion();
    updateResizing();
}

qreal PhotoGrid::nearestZoom(qreal zoom) const {
    return nearestOf(kZoomLadder, zoom);
}

// Settles on the neighbouring step once a gesture or slider drag lets go
void PhotoGrid::finishZoom() {
    m_gesture = false;
    const qreal step = nearestOf(kZoomLadder, m_zoom);
    startAnim(m_zoomAnim, m_zoom, step);
    if (m_ctrl) {
        m_ctrl->setViewZoom(false, step);
    }
    updateResizing();
}

void PhotoGrid::finishImageZoom() {
    m_gesture = false;
    const int step = nearestOf(kImageLadder, 180 * m_factor);
    startAnim(m_factorAnim, m_factor, step / 180.0);
    if (m_ctrl) {
        m_ctrl->setCellSize(step, 0);
    }
    updateResizing();
}

void PhotoGrid::startAnim(Ease &ease, qreal from, qreal to) {
    if (!m_animate || from == to) {
        ease.running = false;
        if (&ease == &m_zoomAnim) {
            setZoom(to);
        } else {
            setImageFactor(to);
        }
        updateResizing();
        return;
    }
    ease.running = true;
    ease.from = from;
    ease.to = to;
    ease.start = m_clock.elapsed();
    updateResizing();
    requestFrames();
}

// ── Data ─────────────────────────────────────────────────────────────────────

void PhotoGrid::reloadLater() {
    m_stale = true;
    // A zoom step only regroups the core's rows for the new column count; the
    // photos are the same, so they are read once the zoom has settled
    if (resizing() || m_reloadQueued) {
        return;
    }
    m_reloadQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_reloadQueued = false;
        if (m_stale && !resizing()) {
            reload();
        }
    });
}

void PhotoGrid::reload() {
    PANO_PROFILE("grid: take changed folders");
    m_stale = false;
    if (!m_ctrl) {
        return;
    }
    // Where things are on screen now is kept through the change
    if (!m_pendingAnchor.valid) {
        m_pendingAnchor = currentAnchor();
    }
    // Only folders whose content changed are read and converted; the others
    // are kept (their text is shared, not copied) with their numbering updated
    QHash<quint64, int> held;
    held.reserve(m_sections.size());
    std::vector<uint64_t> known;
    known.reserve(size_t(m_sections.size()));
    for (int i = 0; i < m_sections.size(); ++i) {
        held.insert(m_sections[i].stamp, i);
        known.push_back(m_sections[i].stamp);
    }
    const rcore::GridUpdate update =
        rcore::grid_update(*m_ctrl->core(), rust::Slice<const uint64_t>(known.data(), known.size()));
    QHash<quint64, const rcore::GridSection *> changed;
    for (const rcore::GridSection &g : update.changed) {
        changed.insert(g.stamp, &g);
    }
    QVector<Section> next;
    next.reserve(qsizetype(update.stamps.size()));
    for (size_t k = 0; k < update.stamps.size(); ++k) {
        const quint64 stamp = update.stamps[k];
        Section s;
        const int first = update.first_indices[k];
        if (const rcore::GridSection *g = changed.value(stamp)) {
            s.stamp = stamp;
            s.heading = g->heading;
            s.folderPath = g->folder_path;
            s.directCount = g->direct_count;
            s.isRoot = g->is_root;
            s.collapsed = g->collapsed;
            s.loading = g->loading;
            s.flattened = g->flattened;
            s.chipNames.reserve(qsizetype(g->children.size()));
            s.chipPaths.reserve(qsizetype(g->children.size()));
            s.chipLoading.reserve(qsizetype(g->children.size()));
            for (const rcore::GridChild &child : g->children) {
                s.chipNames.append(child.name);
                s.chipPaths.append(child.path);
                s.chipLoading.append(child.loading);
            }
        } else {
            s = m_sections[held.value(stamp)];
            // Earlier folders may have come or gone: renumber its photos
            if (!s.photos.isEmpty() && s.photos.first().index != first) {
                for (int i = 0; i < s.photos.size(); ++i) {
                    s.photos[i].index = first + i;
                }
            }
        }
        if (s.bornAt < 0 && !m_sectionOf.contains(s.folderPath)) {
            s.bornAt = m_clock.elapsed(); // a folder that was not shown before
        }
        s.sectionIndex = update.section_indices[k];
        s.first = first;
        s.count = update.counts[k];
        // Folding keeps the photos (the stamp does not change): it only hides or shows them
        s.collapsed = update.collapsed[k];
        next.append(std::move(s));
    }
    m_sections = std::move(next);
    m_sectionOf.clear();
    for (int s = 0; s < m_sections.size(); ++s) {
        m_sectionOf.insert(m_sections[s].folderPath, s);
    }
    m_needLayout = true;
    polish();
}

std::pair<int, int> PhotoGrid::locate(int index) const {
    // Sections hold consecutive numbers, in order
    auto it = std::upper_bound(m_sections.cbegin(), m_sections.cend(), index,
                               [](int i, const Section &s) { return i < s.first; });
    while (it != m_sections.cbegin()) {
        --it;
        if (index >= it->first && index < it->first + it->count) {
            return {int(it - m_sections.cbegin()), index - it->first};
        }
        if (it->count > 0) {
            break; // an earlier section with photos ends before index
        }
    }
    return {-1, -1};
}

bool PhotoGrid::loadSection(int s) {
    Section &section = m_sections[s];
    if (section.loaded) {
        return true;
    }
    PANO_PROFILE("grid: stream in photos");
    const rcore::GridPhotos got = rcore::grid_photos(*m_ctrl->core(), section.sectionIndex, section.stamp);
    if (!got.current) {
        return false; // a reload is on its way
    }
    section.photos.clear();
    section.photos.reserve(qsizetype(got.photos.size()));
    for (const rcore::GridPhoto &p : got.photos) {
        section.photos.append({p.index, p.name, p.path, p.thumb});
    }
    section.loaded = true;
    section.loadedAt = m_clock.elapsed();
    return true;
}

QString PhotoGrid::photoPath(int index) {
    const auto [s, i] = locate(index);
    if (s < 0 || !loadSection(s) || i >= m_sections[s].photos.size()) {
        return {};
    }
    return m_sections[s].photos[i].path;
}

void PhotoGrid::stream() {
    if (!m_ctrl || m_sections.isEmpty() || m_laidWidth < 0) {
        return;
    }
    // Nearest the view first: what is in view, then a screen either side (where
    // scrolling goes next), then outwards until every section is in
    QElapsedTimer budget;
    budget.start();
    const qreal view = height();
    const qreal top = m_position;
    const qreal bottom = m_position + view;
    const int at = std::max(0, sectionAt(top));
    bool placeAgain = false;
    bool more = false;
    for (int step = 0; step < 2 * m_sections.size(); ++step) {
        const int s = step % 2 == 0 ? at + step / 2 : at - 1 - step / 2;
        if (s < 0 || s >= m_sections.size()) {
            if (at + step / 2 >= m_sections.size() && at - 1 - step / 2 < 0) {
                break;
            }
            continue;
        }
        Section &section = m_sections[s];
        if (section.loaded || section.count == 0) {
            continue;
        }
        // What is in view, or a screen either side, is loaded whole; the rest in slices
        const bool near = section.end >= top - view && section.headerY <= bottom + view;
        if (!near && budget.elapsed() >= 3) {
            more = true;
            break;
        }
        if (!loadSection(s)) {
            continue;
        }
        if (section.end >= top - view && section.headerY <= bottom + view) {
            placeAgain = true;
        }
    }
    if (placeAgain) {
        place();
    }
    if (more) {
        QTimer::singleShot(0, this, [this] { polish(); }); // the next slice, next frame
    }
}

// ── Layout ───────────────────────────────────────────────────────────────────

void PhotoGrid::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        if (newGeometry.width() != oldGeometry.width() && !resizing()) {
            setRest(); // the headers span the width
        }
        m_needLayout = true;
        polish();
    }
}

void PhotoGrid::itemChange(ItemChange change, const ItemChangeData &value) {
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange) {
        m_framesConnected = false;
        if (value.window) {
            connect(value.window, &QQuickWindow::afterAnimating, this, &PhotoGrid::onFrame);
            m_framesConnected = true;
        }
    }
}

// Runs once per frame, before the frame is drawn, however many changes asked for it
void PhotoGrid::updatePolish() {
    if (m_needLayout) {
        layout();
    } else {
        place();
        placeOverlays();
    }
    stream();
    prefetch();
    if (m_motion.isValid() && m_motion.elapsed() < kStillMs) {
        m_still.start(int(kStillMs - m_motion.elapsed()) + 5);
    }
    update(); // the cards are drawn from what the grid knows now
}

// While the view is still, asks for the thumbnails of everything around it, nearest first, so
// that scrolling finds them decoded: they are decoded on background threads, kept for the
// session, and drawn as soon as they are ready. Nothing here makes a UI object.
void PhotoGrid::prefetch() {
    ThumbService *thumbs = m_ctrl ? m_ctrl->thumbService() : nullptr;
    if (!thumbs || m_sections.isEmpty() || m_laidWidth < 0 || m_needLayout) {
        return;
    }
    if (m_prefetchDim != m_thumbSize) {
        m_prefetchDim = m_thumbSize;
        for (Section &sec : m_sections) {
            sec.requested = 0;
        }
    }
    if (memory::tight()) {
        return;
    }
    const qreal centre = m_position + height() / 2;
    const int at = std::max(0, sectionAt(m_position));
    int budget = 240;
    bool more = false;
    for (int step = 0; step < 2 * m_sections.size() && budget > 0; ++step) {
        const int s = step % 2 == 0 ? at + step / 2 : at - 1 - step / 2;
        if (s < 0 || s >= m_sections.size()) {
            if (at + step / 2 >= m_sections.size() && at - 1 - step / 2 < 0) {
                break;
            }
            continue;
        }
        Section &sec = m_sections[s];
        if (sec.count == 0 || sec.collapsed || sec.requested >= sec.count) {
            continue;
        }
        if (!sec.loaded && !loadSection(s)) {
            continue;
        }
        if (thumbs->pending() > 500) {
            more = true;
            break;
        }
        for (; sec.requested < sec.photos.size() && budget > 0; ++sec.requested, --budget) {
            const int row = sec.requested / std::max(1, m_m.columns);
            const qreal y = sec.photosY + row * m_m.rowHeight;
            const int priority = 1'000'000 - int(std::min<qreal>(1'000'000, std::abs(y - centre)));
            thumbs->request(sec.photos[sec.requested].path, m_prefetchDim, priority);
        }
        if (sec.requested < sec.count) {
            more = true;
        }
    }
    if (more || budget <= 0) {
        QTimer::singleShot(60, this, [this] { polish(); });
    }
}

// The cards in view, described from plain data for the card layer to draw
QSGNode *PhotoGrid::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    auto *layer = static_cast<CardLayer *>(old);
    ThumbService *thumbs = m_ctrl ? m_ctrl->thumbService() : nullptr;
    if (!thumbs || !window() || m_laidWidth < 0 || m_sections.isEmpty()) {
        delete old;
        return nullptr;
    }
    if (!layer) {
        layer = new CardLayer(window(), thumbs);
    }
    PANO_PROFILE("cards: describe");
    const qreal top = m_position - 40;
    const qreal bottom = m_position + height() + 40;
    const qreal step = m_m.cell + m_m.gap;
    const qreal centre = m_position + height() / 2;
    const qint64 now = m_clock.elapsed();
    const int columns = std::max(1, m_m.columns);
    const int cursor = m_ctrl->cursorPhotoIndex();
    auto ramp = [](qreal t) { return std::clamp(t, 0.0, 1.0); };

    // Standing still, so being looked at: the cards in and near the view are shown sharp
    const bool still = !resizing() && (!m_motion.isValid() || m_motion.elapsed() >= kStillMs) && !memory::tight();
    QVector<CardDraw> cards;
    bool arriving = false; // a section on show is still fading in: its next frame is due
    for (int s = std::max(0, sectionAt(top)); s < m_sections.size(); ++s) {
        const Section &sec = m_sections[s];
        if (sec.headerY > bottom) {
            break;
        }
        if (sec.end < top || sec.collapsed || sec.count == 0) {
            continue;
        }
        // The folder arrives in stages: its header, then its space with empty cards, then
        // the cards' names and pictures. A folder that was there already is simply drawn.
        qreal frame = 1;
        qreal detail = sec.loaded ? 1 : 0;
        arriving = arriving || (sec.bornAt >= 0 && now - sec.bornAt < 1000)
            || (sec.loaded && sec.loadedAt >= 0 && now - sec.loadedAt < 400);
        if (sec.bornAt >= 0 && now - sec.bornAt < 1000) {
            frame = ramp((now - sec.bornAt - 80) / 180.0);
            detail = sec.loaded ? ramp((now - std::max<qint64>(sec.loadedAt, sec.bornAt + 260)) / 160.0) : 0;
        } else if (sec.loaded && sec.loadedAt >= 0 && now - sec.loadedAt < 400) {
            detail = ramp((now - sec.loadedAt) / 160.0);
        }
        const int firstRow = std::max(0, int(std::floor((top - sec.photosY) / m_m.rowHeight)));
        const int lastRow = int(std::ceil((bottom - sec.photosY) / m_m.rowHeight));
        const int last = std::min(sec.count, (lastRow + 1) * columns);
        for (int i = firstRow * columns; i < last; ++i) {
            CardDraw card;
            const qreal y = std::round(sec.photosY + (i / columns) * m_m.rowHeight);
            card.rect = QRectF(std::round((i % columns) * step), y, m_m.cardSize, m_m.cardHeight);
            card.frame = frame;
            card.detail = detail;
            if (sec.loaded && i < sec.photos.size()) {
                const Photo &p = sec.photos[i];
                card.name = p.name;
                card.thumbKey = p.thumb;
                card.thumbPath = p.path;
                card.priority = 2'000'000 - int(std::min<qreal>(1'000'000, std::abs(y - centre)));
                card.selected = m_ctrl->isPhotoSelected(p.index);
                card.current = p.index == cursor;
                card.hovered = p.index == m_hoverIndex;
                card.badge = (card.selected || card.hovered) && m_m.cell >= 70;
                card.sharp = still;
            }
            cards.append(card);
        }
    }

    // Cards a screen either side of the view are made ready (picture, name) while the view is
    // still, so that scrolling finds them complete and the whole next screen appears at once
    if (m_motion.isValid() && m_motion.elapsed() >= kStillMs && !memory::tight()) {
        const qreal wideTop = m_position - 1.5 * height();
        const qreal wideBottom = m_position + 2.5 * height();
        QVector<std::pair<qreal, CardDraw>> warm;
        for (int s = std::max(0, sectionAt(wideTop)); s < m_sections.size() && warm.size() < 400; ++s) {
            const Section &sec = m_sections[s];
            if (sec.headerY > wideBottom) {
                break;
            }
            if (sec.end < wideTop || sec.collapsed || sec.count == 0 || !sec.loaded) {
                continue;
            }
            const int firstRow = std::max(0, int(std::floor((wideTop - sec.photosY) / m_m.rowHeight)));
            const int lastRow = int(std::ceil((wideBottom - sec.photosY) / m_m.rowHeight));
            const int last = std::min(std::min<int>(sec.count, sec.photos.size()), (lastRow + 1) * columns);
            for (int i = firstRow * columns; i < last; ++i) {
                const qreal y = std::round(sec.photosY + (i / columns) * m_m.rowHeight);
                if (y + m_m.cardHeight >= top && y <= bottom) {
                    continue; // in view: drawn above
                }
                CardDraw card;
                card.warm = true;
                card.sharp = still && y + m_m.cardHeight >= m_position - height() / 2 && y <= m_position + 1.5 * height();
                card.detail = 1;
                card.rect = QRectF(std::round((i % columns) * step), y, m_m.cardSize, m_m.cardHeight);
                card.name = sec.photos[i].name;
                card.thumbKey = sec.photos[i].thumb;
                card.thumbPath = sec.photos[i].path;
                card.priority = 1'500'000 - int(std::min<qreal>(1'000'000, std::abs(y - centre)));
                warm.append({std::abs(y - centre), card});
            }
        }
        std::sort(warm.begin(), warm.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (int i = 0; i < warm.size() && i < 400; ++i) {
            cards.append(warm[i].second);
        }
    }

    CardStyle style;
    style.background = m_background.isValid() ? m_background : QColor(0x20, 0x22, 0x26);
    style.alternate = m_alternate.isValid() ? m_alternate : QColor(0x2a, 0x2d, 0x32);
    style.highlight = m_highlight.isValid() ? m_highlight : QColor(0x3d, 0xae, 0xe9);
    style.text = m_textColor.isValid() ? m_textColor : QColor(0xef, 0xf0, 0xf1);
    style.cornerRadius = m_cornerRadius;
    style.padding = m_rest.cardPadding;
    style.restCard = m_rest.cardSize;
    style.restCaption = m_rest.captionHeight;
    style.scale = m_rest.cell > 0 ? m_m.cell / m_rest.cell : 1;
    style.captionRoom = m_rest.captionRoom;
    style.margin = m_smallSpacing + 2;
    style.font = QFontDatabase::systemFont(QFontDatabase::SmallestReadableFont);
    style.font.setPointSizeF(style.font.pointSizeF() * restTextZoom());
    style.thumbDim = m_thumbSize;
    style.pixelRatio = window()->effectiveDevicePixelRatio();
    style.origin = mapToScene(QPointF(0, 0));
    if (!resizing()) {
        const qreal area = m_m.cardSize - 2 * style.padding * style.scale - 4;
        style.sharpDim = area >= 16 ? int(std::lround(area * style.pixelRatio)) : 0;
    }
    style.badgesFit = m_m.cell >= 70;
    style.releaseFar = m_releaseFar;
    m_releaseFar = false;

    // The fade-in is driven by the clock, so nothing but a frame of its own finishes it: without
    // one, a view that changes once (an aggregate, a flattened folder) would stay half drawn
    // until the next event
    if (layer->update(cards, style, m_position) || arriving) {
        QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
    }
    return layer;
}

// ── Hover, and clicks on cards (there is no item under the pointer to take them) ──────────

QRectF PhotoGrid::cardRectOf(int index) const {
    const auto [s, i] = locate(index);
    if (s < 0) {
        return {};
    }
    const Section &sec = m_sections[s];
    const int columns = std::max(1, m_m.columns);
    return QRectF((i % columns) * (m_m.cell + m_m.gap), sec.photosY + (i / columns) * m_m.rowHeight, m_m.cardSize,
                  m_m.cardHeight);
}

// Whether a point (in the grid's coordinates) is on the + / − button of card `index`
bool PhotoGrid::onBadge(QPointF point, int index) const {
    if (index < 0 || m_m.cell < 70) {
        return false;
    }
    const qreal scale = m_rest.cell > 0 ? m_m.cell / m_rest.cell : 1;
    const QRectF card = cardRectOf(index).translated(0, -m_position);
    const QRectF button(card.left() + 8 * scale, card.top() + 8 * scale, 24 * scale, 24 * scale);
    return button.contains(point);
}

void PhotoGrid::hoverMoveEvent(QHoverEvent *event) {
    const int index = photoAt(event->position());
    setCursor(index >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (index != m_hoverIndex) {
        m_hoverIndex = index;
        update();
    }
}

void PhotoGrid::hoverLeaveEvent(QHoverEvent *) {
    if (m_hoverIndex >= 0) {
        m_hoverIndex = -1;
        update();
    }
}

void PhotoGrid::mouseDoubleClickEvent(QMouseEvent *event) {
    const int index = photoAt(event->position());
    m_pressed = false;
    if (index >= 0 && event->button() == Qt::LeftButton) {
        photoActivated(index);
    }
}

qreal PhotoGrid::cursorViewTop() const {
    const QRectF cursor = cursorRect();
    if (cursor.isNull() || cursor.bottom() <= m_position || cursor.top() >= m_position + height()) {
        return -1;
    }
    return cursor.top() - m_position;
}

PhotoGrid::Anchor PhotoGrid::currentAnchor() const {
    Anchor anchor;
    if (m_sections.isEmpty() || m_laidWidth < 0) {
        return anchor;
    }
    // A zoom done with the mouse (wheel, pinch, slider) holds what is under the pointer,
    // vertically. Anything else, the keyboard's zoom included, holds the cursor.
    if (m_gestureAnchorY >= 0) {
        return anchorAt(m_gestureAnchorY);
    }
    const QRectF cursor = cursorRect();
    if (!cursor.isNull() && cursor.bottom() > m_position && cursor.top() < m_position + height()) {
        anchor.valid = true;
        anchor.cursor = true;
        anchor.viewY = cursor.top() - m_position;
        return anchor;
    }
    if (m_position > 0) {
        return anchorAt(0);
    }
    return anchor;
}

PhotoGrid::Anchor PhotoGrid::anchorAt(qreal viewY) const {
    Anchor anchor;
    const qreal logical = m_position + viewY;
    const int s = sectionAt(logical);
    if (s < 0) {
        return anchor;
    }
    const Section &section = m_sections[s];
    anchor.valid = true;
    anchor.viewY = viewY;
    if (logical < section.photosY || section.count == 0) {
        anchor.folder = section.folderPath;
        anchor.fraction = (logical - section.headerY) / std::max<qreal>(1, section.headerHeight);
        return anchor;
    }
    const int row = std::max(0, int((logical - section.photosY) / m_m.rowHeight));
    const int i = std::min<int>(section.count - 1, row * m_m.columns);
    anchor.folder = section.folderPath;
    anchor.offset = i;
    anchor.fraction = (logical - (section.photosY + row * m_m.rowHeight)) / m_m.rowHeight;
    return anchor;
}

qreal PhotoGrid::anchorTarget(const Anchor &anchor) const {
    if (anchor.offset >= 0) {
        const auto found = m_sectionOf.constFind(anchor.folder);
        if (found == m_sectionOf.cend()) {
            return -1;
        }
        const Section &section = m_sections[*found];
        const int i = std::min(anchor.offset, std::max(0, section.count - 1));
        const qreal rowY = section.photosY + (i / m_m.columns) * m_m.rowHeight;
        return rowY + anchor.fraction * m_m.rowHeight - anchor.viewY;
    }
    const auto s = m_sectionOf.constFind(anchor.folder);
    if (s == m_sectionOf.cend()) {
        return -1;
    }
    const Section &section = m_sections[*s];
    return section.headerY + anchor.fraction * section.headerHeight - anchor.viewY;
}

void PhotoGrid::layout() {
    PANO_PROFILE("grid: layout");
    if (width() <= 0) {
        return;
    }
    const Anchor anchor = m_pendingAnchor.valid ? m_pendingAnchor : currentAnchor();
    m_pendingAnchor = {};

    m_m = metricsFor(m_zoom, m_factor, width());
    qreal y = m_smallSpacing;
    for (Section &s : m_sections) {
        s.headerY = y;
        s.headerHeight = m_m.headerCardHeight + (s.chips() ? m_m.chipRowHeight : 0)
                       + headerSpace(s.sectionIndex, m_zoom);
        s.photosY = y + s.headerHeight + qRound(m_mediumSpacing);
        const int rows = (s.count + m_m.columns - 1) / m_m.columns;
        s.end = s.photosY + rows * m_m.rowHeight;
        y = s.end;
    }
    m_totalHeight = y + m_gridUnit;
    // Compounding flicks top out where the whole view passes in about three seconds
    m_momentum.setTopSpeed(m_totalHeight / 3.0);
    m_laidWidth = width();
    m_needLayout = false;

    // Put back what was anchored where it was on screen
    const qreal before = m_position;
    qreal wanted = m_position;
    if (anchor.valid && anchor.cursor) {
        const QRectF cursor = cursorRect();
        if (!cursor.isNull()) {
            const qreal room = std::max<qreal>(0, height() - cursor.height());
            wanted = cursor.top() - std::clamp(anchor.viewY, 0.0, room);
        }
    } else if (anchor.valid) {
        const qreal target = anchorTarget(anchor);
        if (target >= 0) {
            wanted = target;
        }
    }
    apply(wanted);
    if (m_following) {
        m_target = std::clamp(m_target + (m_position - before), 0.0, maximum());
    }
    // A folder flattened, files arriving above, the columns changing: the focus
    // has moved in the content, and the camera goes with it
    if (m_follow && m_carryViewY < 0 && !m_banding && m_gestureAnchorY < 0) {
        const QRectF cursor = cursorRect();
        if (!cursor.isNull()) {
            const qreal target = std::clamp(cameraFor(cursor), 0.0, maximum());
            if (m_following) {
                m_target = target;
            } else {
                apply(target);
            }
        }
    }

    place();
    placeOverlays();
    emit layoutChanged();
    if (!resizing() && m_ctrl && m_ctrl->columns() != m_m.columns) {
        m_ctrl->setColumns(m_m.columns); // keyboard Up / Down follow the wrapping
    }
}

// ── Items ────────────────────────────────────────────────────────────────────

QQuickItem *PhotoGrid::createItem(QQmlComponent *component) {
    PANO_PROFILE(component == m_headerDelegate ? "QML: create header" : "QML: create overlay");
    if (!component) {
        return nullptr;
    }
    QQmlContext *context = component->creationContext();
    if (!context) {
        context = qmlContext(this);
    }
    QObject *object = component->beginCreate(context);
    auto *item = qobject_cast<QQuickItem *>(object);
    if (!item) {
        delete object;
        return nullptr;
    }
    QQmlEngine::setObjectOwnership(item, QQmlEngine::CppOwnership);
    item->setParent(m_content);
    item->setParentItem(m_content);
    component->completeCreate();
    return item;
}

void PhotoGrid::fillHeader(QQuickItem *item, const Section &s) {
    PANO_PROFILE("QML: fill header");
    item->setProperty("heading", s.heading);
    item->setProperty("folderPath", s.folderPath);
    item->setProperty("directCount", s.directCount);
    item->setProperty("isRoot", s.isRoot);
    item->setProperty("chipNames", s.chipNames);
    item->setProperty("chipPaths", s.chipPaths);
    item->setProperty("chipLoading", QVariant::fromValue(s.chipLoading));
    item->setProperty("sectionIndex", s.sectionIndex);
    item->setProperty("isCollapsed", s.collapsed);
    item->setProperty("isLoading", s.loading);
    item->setProperty("isFlattened", s.flattened);
    item->setProperty("selected", m_ctrl && m_ctrl->isFolderSelected(s.folderPath));
    item->setProperty("current", m_ctrl && m_ctrl->cursorPhotoIndex() < 0
                                     && m_ctrl->cursorFolderPath() == s.folderPath);
}

// Puts an item wherever the layout wants one, in and around the view; the rest
// are hidden and kept for reuse
void PhotoGrid::place() {
    PANO_PROFILE("grid: place items");
    if (m_placing || m_laidWidth < 0) {
        return;
    }
    m_placing = true;
    const qreal top = m_position - kMargin;
    const qreal bottom = m_position + height() + kMargin;

    QVector<std::pair<QString, QPointF>> wantedHeaders;
    QVector<int> headerSections;
    QHash<QString, int> seen;
    auto unique = [&seen](const QString &key) {
        const int n = seen.value(key, 0);
        seen.insert(key, n + 1);
        return n == 0 ? key : key + QChar(0) + QString::number(n);
    };
    for (int s = std::max(0, sectionAt(top)); s < m_sections.size(); ++s) {
        const Section &section = m_sections[s];
        if (section.headerY > bottom) {
            break;
        }
        if (section.end < top) {
            continue;
        }
        if (section.headerY + section.headerHeight >= top) {
            wantedHeaders.append({unique(QStringLiteral("H") + section.folderPath),
                                  QPointF(0, std::round(section.headerY))});
            headerSections.append(s);
        }
    }

    // An item is filled again only when what it shows changed: re-setting a
    // header's folder chips, for one, rebuilds them
    m_createBudget.start();
    m_createDeferred = false;
    const qint64 now = m_clock.elapsed();
    auto isNew = [now](qint64 at) { return at >= 0 && now - at < 300; };
    const QVector<int> freshHeaders = assign(m_headers, m_headerDelegate, wantedHeaders, true,
        [&](int k) {
            const Section &s = m_sections[headerSections[k]];
            return quint64(qHashMulti(1, s.stamp, s.sectionIndex, s.collapsed)) | 1;
        },
        [&](QQuickItem *item, int k) { fillHeader(item, m_sections[headerSections[k]]); });
    for (int k : freshHeaders) {
        if (isNew(m_sections[headerSections[k]].bornAt)) {
            QMetaObject::invokeMethod(m_headers.value(wantedHeaders[k].first).item, "appear");
        }
    }
    if (m_createDeferred) {
        QTimer::singleShot(0, this, [this] { polish(); });
    }

    // Sizes: laid out at rest, scaled by the GPU while a zoom moves
    const qreal headerScale = m_zoom / m_restZoom;
    for (int k = 0; k < wantedHeaders.size(); ++k) {
        const Section &section = m_sections[headerSections[k]];
        QQuickItem *item = m_headers.value(wantedHeaders[k].first).item;
        if (!item) {
            continue;
        }
        item->setSize(QSizeF(width() / headerScale,
                             m_rest.headerCardHeight + (section.chips() ? m_rest.chipRowHeight : 0)
                                 + headerSpace(section.sectionIndex, m_restZoom)));
        item->setTransformOrigin(QQuickItem::TopLeft);
        item->setScale(headerScale);
    }
    m_placing = false;
}

QVector<int> PhotoGrid::assign(QHash<QString, Live> &live, QQmlComponent *component,
                       const QVector<std::pair<QString, QPointF>> &wanted, bool header,
                       const std::function<quint64(int)> &stampOf,
                       const std::function<void(QQuickItem *, int)> &fill) {
    QVector<int> fresh;
    bool revived = false;
    Q_UNUSED(header)
    QSet<QString> keys;
    keys.reserve(wanted.size());
    for (const auto &w : wanted) {
        keys.insert(w.first);
    }
    // Out of view: hidden, kept
    for (auto it = live.begin(); it != live.end();) {
        if (!keys.contains(it.key())) {
            it->item->setVisible(false);
            m_retired.insert(it.key(), *it);
            it = live.erase(it);
        } else {
            ++it;
        }
    }
    for (int k = 0; k < wanted.size(); ++k) {
        auto found = live.find(wanted[k].first);
        if (found == live.end()) {
            const auto kept = m_retired.find(wanted[k].first);
            if (kept != m_retired.end()) {
                // Back in view: the same item, as it was
                found = live.insert(wanted[k].first, *kept);
                m_retired.erase(kept);
                revived = true;
            } else if (m_createBudget.elapsed() < 6) {
                QQuickItem *item = createItem(component);
                if (!item) {
                    continue;
                }
                found = live.insert(wanted[k].first, {item, 0});
                fresh.append(k);
            } else {
                m_createDeferred = true; // the rest streams in next frame
                continue;
            }
        }
        const quint64 stamp = stampOf(k);
        if (found->stamp != stamp) {
            fill(found->item, k);
            found->stamp = stamp;
        }
        found->item->setPosition(wanted[k].second);
        found->item->setVisible(true);
    }
    if (revived) {
        QTimer::singleShot(0, this, [this] { refreshStates(); }); // selection may have changed meanwhile
    }
    return fresh;
}

// Selection and cursor, after either changed
void PhotoGrid::refreshStates() {
    PANO_PROFILE("grid: selection states");
    if (!m_ctrl) {
        return;
    }
    const int cursor = m_ctrl->cursorPhotoIndex();
    const QString cursorFolder = m_ctrl->cursorFolderPath();
    for (const Live &live : std::as_const(m_headers)) {
        const QString path = live.item->property("folderPath").toString();
        live.item->setProperty("selected", m_ctrl->isFolderSelected(path));
        live.item->setProperty("current", cursor < 0 && path == cursorFolder);
    }
    update(); // the cards are drawn from the selection as it is now
    emit selectionStateChanged();
}

void PhotoGrid::placeOverlays() {
    // The cursor's outline
    if (!m_cursorItem) {
        m_cursorItem = createItem(m_cursorDelegate);
    }
    if (m_cursorItem) {
        const QRectF rect = cursorRect();
        m_cursorItem->setVisible(!rect.isNull());
        if (!rect.isNull()) {
            m_cursorItem->setZ(6);
            m_cursorItem->setPosition(QPointF(std::round(rect.x()) - 2, std::round(rect.y()) - 2));
            m_cursorItem->setSize(QSizeF(std::round(rect.width()) + 4, std::round(rect.height()) + 4));
        }
    }
    // The folder a drag is over: its whole section, dead space included
    if (!m_dropItem) {
        m_dropItem = createItem(m_dropDelegate);
    }
    if (m_dropItem) {
        const QRectF rect = m_dropPath.isEmpty() ? QRectF() : sectionRect(m_dropPath);
        m_dropItem->setVisible(!rect.isNull());
        if (!rect.isNull()) {
            m_dropItem->setZ(5);
            m_dropItem->setPosition(QPointF(0, rect.y()));
            m_dropItem->setSize(QSizeF(width(), rect.height()));
        }
    }
    // The rubber band
    if (!m_bandItem) {
        m_bandItem = createItem(m_bandDelegate);
    }
    if (m_bandItem) {
        m_bandItem->setVisible(m_banding);
        if (m_banding) {
            const QRectF band = QRectF(m_bandStart, m_bandEnd).normalized();
            m_bandItem->setZ(7);
            m_bandItem->setPosition(band.topLeft());
            m_bandItem->setSize(band.size());
        }
    }
}

void PhotoGrid::setDropPath(const QString &path) {
    if (path == m_dropPath) {
        return;
    }
    m_dropPath = path;
    placeOverlays();
    emit dropPathChanged();
}

// ── Geometry Queries ─────────────────────────────────────────────────────────

int PhotoGrid::sectionAt(qreal y) const {
    int lo = 0;
    int hi = int(m_sections.size()) - 1;
    if (hi < 0) {
        return -1;
    }
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (m_sections[mid].headerY <= y) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    return lo;
}

QRectF PhotoGrid::cursorRect() const {
    if (!m_ctrl || m_laidWidth < 0) {
        return {};
    }
    const int index = m_ctrl->cursorPhotoIndex();
    if (index >= 0) {
        const auto [sec, i] = locate(index);
        if (sec < 0) {
            return {};
        }
        const Section &s = m_sections[sec];
        return QRectF((i % m_m.columns) * (m_m.cell + m_m.gap),
                      s.photosY + (i / m_m.columns) * m_m.rowHeight, m_m.cardSize, m_m.cardHeight);
    }
    const auto s = m_sectionOf.constFind(m_ctrl->cursorFolderPath());
    if (s == m_sectionOf.cend()) {
        return {};
    }
    const Section &section = m_sections[*s];
    const qreal card = m_m.headerCardHeight + (section.chips() ? m_m.chipRowHeight : 0);
    return QRectF(0, section.headerY + section.headerHeight - card, width(), card);
}

bool PhotoGrid::itemUnder(qreal x, qreal y) const {
    const QPointF point = mapFromScene(QPointF(x, y));
    return isVisible() && contains(point) && (photoAt(point) >= 0 || headerAt(point) >= 0);
}

QRectF PhotoGrid::sectionRect(const QString &folderPath) const {
    const auto s = m_sectionOf.constFind(folderPath);
    if (s == m_sectionOf.cend() || m_laidWidth < 0) {
        return {};
    }
    const Section &section = m_sections[*s];
    return QRectF(0, section.headerY, width(), std::max<qreal>(1, section.end - section.headerY));
}

int PhotoGrid::photoAt(QPointF point) const {
    const qreal y = m_position + point.y();
    const int s = sectionAt(y);
    if (s < 0 || point.x() < 0) {
        return -1;
    }
    const Section &section = m_sections[s];
    if (y < section.photosY) {
        return -1;
    }
    const int row = int((y - section.photosY) / m_m.rowHeight);
    const qreal within = y - (section.photosY + row * m_m.rowHeight);
    const qreal step = m_m.cell + m_m.gap;
    const int column = int(point.x() / step);
    const int i = row * m_m.columns + column;
    if (column >= m_m.columns || point.x() - column * step > m_m.cell || within > m_m.cardHeight
        || i >= section.count) {
        return -1;
    }
    return section.first + i;
}

int PhotoGrid::headerAt(QPointF point) const {
    const qreal y = m_position + point.y();
    const int s = sectionAt(y);
    if (s < 0) {
        return -1;
    }
    const Section &section = m_sections[s];
    const qreal cardTop = section.headerY + headerSpace(section.sectionIndex, m_zoom);
    return y >= cardTop && y <= section.headerY + section.headerHeight ? s : -1;
}

QString PhotoGrid::dropTargetAt(qreal x, qreal y) const {
    if (!m_ctrl || x < 0 || y < 0 || x > width() || y > height()) {
        return {};
    }
    if (m_ctrl->inAggregate()) {
        return {};
    }
    const qreal logical = m_position + y;
    QString path = m_ctrl->rootPath();
    if (logical < m_totalHeight - m_gridUnit && !m_sections.isEmpty()) {
        const int s = sectionAt(logical);
        path = m_sections[s].folderPath;
        // A subfolder chip in a header is a target of its own
        if (logical < m_sections[s].photosY) {
            const Live live = m_headers.value(QStringLiteral("H") + path);
            QQuickItem *chips = live.item ? live.item->findChild<QQuickItem *>(QStringLiteral("chipList")) : nullptr;
            if (chips && chips->isVisible()) {
                const QPointF p = chips->mapFromItem(this, QPointF(x, y));
                if (p.y() >= 0 && p.y() <= chips->height()) {
                    int index = -1;
                    QMetaObject::invokeMethod(chips, "indexAt", Q_RETURN_ARG(int, index),
                                              Q_ARG(qreal, p.x() + chips->property("contentX").toReal()),
                                              Q_ARG(qreal, chips->height() / 2));
                    const QStringList &dirs = m_sections[s].chipPaths;
                    if (index >= 0 && index < dirs.size()) {
                        path = dirs[index];
                    }
                }
            }
        }
    }
    return path;
}

QVector<PhotoGrid::MapRow> PhotoGrid::mapRows() const {
    QVector<MapRow> rows;
    if (m_laidWidth < 0) {
        return rows;
    }
    for (const Section &s : m_sections) {
        rows.append({s.headerY, s.photosY - s.headerY, true, s.collapsed, -1, 0, s.folderPath,
                     s.heading + QStringLiteral(" (") + QString::number(s.directCount) + QLatin1Char(')')});
        for (int i = 0; i < s.count; i += m_m.columns) {
            const qreal y = s.photosY + (i / m_m.columns) * m_m.rowHeight;
            rows.append({y, std::min<qreal>(m_m.rowHeight, s.end - y), false, s.collapsed, s.first + i,
                         std::min(m_m.columns, s.count - i), s.folderPath,
                         rows.last().label});
        }
    }
    return rows;
}

// ── Scrolling ────────────────────────────────────────────────────────────────

void PhotoGrid::apply(qreal y) {
    y = std::clamp(y, 0.0, maximum());
    if (y == m_position) {
        return;
    }
    m_position = y;
    m_motion.restart();
    // Drawn on whole pixels: text is only sharp there
    m_content->setY(-std::round(y));
    emit positionChanged();
    if (m_ctrl) {
        m_ctrl->noteScrollPosition(y);
    }
    polish();
}

void PhotoGrid::jumpTo(qreal y) {
    m_follow = false;
    m_following = false;
    apply(y);
}

void PhotoGrid::smoothTo(qreal y) {
    m_follow = false;
    m_momentum.stop();
    m_target = std::clamp(y, 0.0, maximum());
    if (!m_animate) {
        jumpTo(m_target);
        return;
    }
    // Sweeping past thousands of photos only stutters: a far jump lands a screen
    // short and eases in from there
    if (std::abs(m_target - m_position) > height() * 3) {
        apply(m_target - (m_target > m_position ? 1 : -1) * height());
    }
    m_following = true;
    requestFrames();
}

void PhotoGrid::smoothBy(qreal delta) {
    smoothTo((m_following ? m_target : m_position) + delta);
}

void PhotoGrid::stopMotion() {
    m_follow = false;
    m_following = false;
    m_momentum.stop();
}

void PhotoGrid::holdCamera() {
    stopMotion();
    m_cameraHeld = true;
    QTimer::singleShot(0, this, [this] { m_cameraHeld = false; });
}

// The camera follows the cursor as a game's follows its player: the focused item
// stays in the middle of the view
void PhotoGrid::showCursor() {
    m_follow = false; // the layout below must not jump ahead of the glide
    if (m_stale && !resizing()) {
        reload();
    }
    if (m_needLayout) {
        layout();
    }
    placeOverlays();
    if (m_cameraHeld) {
        return;
    }
    const QRectF rect = cursorRect();
    if (rect.isNull()) {
        m_follow = true; // not laid out yet: go there when it is
        return;
    }
    if (m_carryViewY >= 0) {
        // The new prime folder kept the focus: the view is anchored to it, where it was on screen
        const qreal viewY = std::min(m_carryViewY, std::max<qreal>(0, height() - rect.height()));
        m_carryViewY = -1;
        stopMotion();
        jumpTo(rect.top() - viewY);
        return;
    }
    // Every move, not only one that nears an edge
    smoothTo(cameraFor(rect));
    m_follow = true;
}

// At either end of the library the content runs out first (the callers clamp); an
// item taller than the view shows its top
qreal PhotoGrid::cameraFor(const QRectF &cursor) const {
    return cursor.height() >= height() ? cursor.top() : cursor.center().y() - height() / 2;
}

// A page is a viewful of the layout, not a number of rows: rows differ in height
// (headers, photos at any size) and a flattened folder has no headers inside
void PhotoGrid::page(int direction, int mode) {
    if (!m_ctrl) {
        return;
    }
    m_follow = false;
    if (m_stale && !resizing()) {
        reload();
    }
    if (m_needLayout) {
        layout();
    }
    const QRectF cursor = cursorRect();
    if (cursor.isNull()) {
        m_ctrl->jumpRows(direction, mode);
        return;
    }
    // The rows as the core counts them: a header for each folder, then its photos
    struct Row {
        qreal y;
        bool photos;
    };
    QVector<Row> rows;
    int current = -1;
    const int columns = std::max(1, m_m.columns);
    const int photo = m_ctrl->cursorPhotoIndex();
    const QString folder = photo < 0 ? m_ctrl->cursorFolderPath() : QString();
    for (const Section &s : std::as_const(m_sections)) {
        if (photo < 0 && s.folderPath == folder) {
            current = rows.size();
        }
        rows.append({s.headerY, false});
        for (int r = 0; r * columns < s.count; ++r) {
            const int first = s.first + r * columns;
            if (photo >= first && photo < std::min(first + columns, s.first + s.count)) {
                current = rows.size();
            }
            rows.append({s.photosY + r * m_m.rowHeight, true});
        }
    }
    if (current < 0) {
        m_ctrl->jumpRows(direction, mode);
        return;
    }
    // The row of photos nearest to a viewful further on, at least the next one;
    // past the last of them, the end of the view
    const qreal wanted = rows[current].y + direction * height();
    int target = -1;
    for (int r = current + direction; r >= 0 && r < rows.size(); r += direction) {
        if (rows[r].photos && (target < 0 || std::abs(rows[r].y - wanted) < std::abs(rows[target].y - wanted))) {
            target = r;
        }
    }
    if (target < 0) {
        target = direction > 0 ? rows.size() - 1 : 0;
    }
    m_ctrl->jumpRows(target - current, mode);
}

void PhotoGrid::requestFrames() {
    if (window()) {
        window()->update();
    }
}

// Called once per frame by the window, after its animations have advanced and
// before anything is laid out or drawn
void PhotoGrid::onFrame() {
    const qint64 now = m_clock.elapsed();
    if (const QRectF cursor = cursorRect(); !cursor.isNull() && cursor.bottom() > m_position && cursor.top() < m_position + height()) {
        m_cursorViewY = std::max<qreal>(0, cursor.top() - m_position);
    }
    const bool active = m_following || m_momentum.running() || m_zoomAnim.running || m_factorAnim.running || m_banding;
    if (!active) {
        m_lastFrame = -1;
        return;
    }
    const qreal dt = m_lastFrame < 0 ? 1.0 / 120 : std::min(0.25, (now - m_lastFrame) / 1000.0);
    m_lastFrame = now;

    auto ease = [&](Ease &e, auto set) {
        if (!e.running) {
            return;
        }
        const qreal t = std::min(1.0, (now - e.start) / qreal(std::max(1, m_animationDuration)));
        const qreal eased = 1 - std::pow(1 - t, 3); // OutCubic, as Kirigami's animations
        if (t >= 1) {
            e.running = false;
        }
        set(e.from + (e.to - e.from) * eased);
    };
    ease(m_zoomAnim, [this](qreal v) { setZoom(v); });
    ease(m_factorAnim, [this](qreal v) { setImageFactor(v); });
    updateResizing();

    // The camera closes a fixed fraction of the distance per unit of time:
    // smooth at any frame rate and retargetable without a stutter
    if (m_following) {
        const qreal left = m_target - m_position;
        if (std::abs(left) < 0.5) {
            m_following = false;
            apply(m_target);
        } else {
            apply(m_position + left * (1 - std::exp(-dt * 15)));
        }
    }
    // Touchpad momentum, slowing down exponentially
    if (m_momentum.running()) {
        apply(m_position - m_momentum.step(dt).y());
        if (m_position <= 0 || m_position >= maximum()) {
            m_momentum.stop();
        }
    }
    // Dragging the band against the top or bottom edge scrolls on
    if (m_banding) {
        const qreal margin = m_gridUnit * 1.5;
        const qreal y = m_pointer.y();
        const qreal over = y < margin ? y - margin : std::max<qreal>(0, y - (height() - margin));
        if (over != 0) {
            apply(m_position + over * 0.4 * dt * 60);
            updateBand();
        }
    }
    requestFrames();
}

// ── Wheel ────────────────────────────────────────────────────────────────────

void PhotoGrid::wheelEvent(QWheelEvent *event) {
    event->accept();
    m_follow = false;
    m_carryViewY = -1; // the user is steering now
    if (event->modifiers() & Qt::ControlModifier) {
        zoomWheel(event);
        return;
    }
    if (!Momentum::isTouchpad(event)) {
        // A mouse wheel: eased steps of the configured number of lines
        m_momentum.stop();
        const int lines = QGuiApplication::styleHints()->wheelScrollLines();
        smoothBy(-event->angleDelta().y() / 120.0 * lines * m_gridUnit * 2);
        return;
    }
    // A touchpad follows the fingers, then glides on after they lift
    const QPointF moved = m_momentum.feed(event);
    if (!moved.isNull()) {
        jumpTo(m_position - moved.y());
    }
    if (m_momentum.running()) {
        requestFrames();
    }
}

// Ctrl+Wheel zooms the view; with Shift, only the images. Touchpads zoom
// continuously and settle; wheel notches step.
void PhotoGrid::zoomWheel(QWheelEvent *event) {
    const QPoint angle = event->angleDelta();
    const int delta = angle.y() != 0 ? angle.y() : angle.x();
    const bool images = event->modifiers() & Qt::ShiftModifier;
    if (!event->pixelDelta().isNull() && !images) {
        if (!m_wheelSettle.isActive()) {
            startGesture(event->position().y());
        }
        setZoom(m_zoom * std::pow(2.0, delta / 480.0));
        m_wheelSettle.start();
        return;
    }
    m_wheelPending += delta;
    if (std::abs(m_wheelPending) < 120 || !m_ctrl) {
        return;
    }
    const int step = m_wheelPending > 0 ? 1 : -1;
    m_wheelPending = 0;
    if (images) {
        emit m_ctrl->adjustCellSizeRequested(step);
    } else {
        m_gestureAnchorY = event->position().y();
        m_ctrl->zoomView(false, step);
    }
}

// ── Mouse: clicks on empty space, rubber band, dragging the selection ───────

void PhotoGrid::beginPress(QPointF point, Qt::KeyboardModifiers modifiers) {
    stopMotion();
    m_pressed = true;
    m_dragDecided = false;
    m_pressPoint = m_pointer = point;
    m_pressMods = modifiers;
    m_onSelection = !(modifiers & (Qt::ControlModifier | Qt::ShiftModifier)) && pressedOnSelection(point);
}

// Whether the press turned into a rubber band
bool PhotoGrid::movePress(QPointF point) {
    m_pointer = point;
    if (m_banding) {
        updateBand();
        return true;
    }
    if (!m_pressed || m_dragDecided) {
        return false;
    }
    if ((point - m_pressPoint).manhattanLength() < QGuiApplication::styleHints()->startDragDistance()) {
        return false;
    }
    m_dragDecided = true;
    if (m_onSelection) {
        // Dragging the selection hands the files to other applications
        m_pressed = false;
        QTimer::singleShot(0, this, [this] {
            if (m_ctrl) {
                m_ctrl->startFileDrag();
            }
        });
        return false;
    }
    m_bandMode = bandModeFor(m_pressMods);
    m_ctrl->setTreeFocused(false);
    m_ctrl->beginBandSelection();
    m_bandStart = QPointF(std::clamp(m_pressPoint.x(), 0.0, width()), m_position + m_pressPoint.y());
    m_banding = true;
    updateBand();
    requestFrames();
    return true;
}

void PhotoGrid::updateBand() {
    m_bandEnd = QPointF(std::clamp(m_pointer.x(), 0.0, width()),
                        m_position + std::clamp(m_pointer.y(), 0.0, height()));
    const qreal left = std::min(m_bandStart.x(), m_bandEnd.x());
    const qreal right = std::max(m_bandStart.x(), m_bandEnd.x());
    const qreal top = std::min(m_bandStart.y(), m_bandEnd.y());
    const qreal bottom = std::max(m_bandStart.y(), m_bandEnd.y());
    const qreal step = m_m.cell + m_m.gap;

    QVariantList covered;
    QStringList folders;
    for (int s = std::max(0, sectionAt(top)); s < m_sections.size(); ++s) {
        const Section &section = m_sections[s];
        if (section.headerY > bottom) {
            break;
        }
        const qreal cardEnd = section.headerY + section.headerHeight;
        const qreal cardStart = cardEnd - m_m.headerCardHeight - (section.chips() ? m_m.chipRowHeight : 0);
        if (!section.isRoot && cardStart <= bottom && cardEnd >= top) {
            folders.append(section.folderPath);
        }
        const int rows = (section.count + m_m.columns - 1) / m_m.columns;
        const int firstRow = std::max(0, int((top - section.photosY - m_m.cardHeight) / m_m.rowHeight));
        for (int row = firstRow; row < rows; ++row) {
            const qreal y = section.photosY + row * m_m.rowHeight;
            if (y > bottom) {
                break;
            }
            if (y + m_m.cardHeight < top) {
                continue;
            }
            for (int c = 0; c < m_m.columns; ++c) {
                const int i = row * m_m.columns + c;
                const qreal x = c * step;
                if (i < section.count && x <= right && x + m_m.cell >= left) {
                    covered.append(section.first + i);
                }
            }
        }
    }
    m_bandLast = covered.isEmpty() ? -1
                 : (m_bandEnd.y() >= m_bandStart.y() ? covered.last().toInt() : covered.first().toInt());
    m_ctrl->updateBandSelection(covered, folders, m_bandMode);
    placeOverlays();
}

void PhotoGrid::endBand() {
    if (!m_banding) {
        return;
    }
    m_banding = false;
    m_pressed = false;
    m_ctrl->endBandSelection(m_bandMode, m_bandLast);
    placeOverlays();
}

bool PhotoGrid::pressedOnSelection(QPointF point) const {
    if (!m_ctrl) {
        return false;
    }
    const int photo = photoAt(point);
    if (photo >= 0) {
        return m_ctrl->isPhotoSelected(photo);
    }
    const int header = headerAt(point);
    return header >= 0 && m_ctrl->isFolderSelected(m_sections[header].folderPath);
}

void PhotoGrid::mousePressEvent(QMouseEvent *event) {
    if (!m_ctrl) {
        return;
    }
    event->accept();
    m_ctrl->takeKeyboard(); // a click in the view takes the keyboard from wherever it was
    m_pressIndex = photoAt(event->position());
    m_pressBadge = onBadge(event->position(), m_pressIndex);
    if (event->button() == Qt::RightButton) {
        if (m_pressIndex >= 0) {
            photoClicked(m_pressIndex, Qt::RightButton, int(event->modifiers()));
        } else {
            emit emptyMenuRequested(event->position().x(), event->position().y(), true);
        }
        return;
    }
    beginPress(event->position(), event->modifiers());
}

void PhotoGrid::mouseMoveEvent(QMouseEvent *event) {
    movePress(event->position());
}

void PhotoGrid::mouseReleaseEvent(QMouseEvent *event) {
    if (m_banding) {
        endBand();
        return;
    }
    // A click on a card selects it; on its corner button, toggles it
    if (m_pressed && !m_dragDecided && event->button() == Qt::LeftButton && m_pressIndex >= 0) {
        if (m_pressBadge) {
            togglePhotoSelected(m_pressIndex);
        } else {
            photoClicked(m_pressIndex, Qt::LeftButton, int(m_pressMods));
        }
        m_pressed = false;
        return;
    }
    // A click on empty space deselects, as on a desktop
    if (m_pressed && !m_dragDecided && event->button() == Qt::LeftButton
        && !(m_pressMods & (Qt::ControlModifier | Qt::ShiftModifier))) {
        m_ctrl->beginBandSelection();
        m_ctrl->updateBandSelection({}, {}, 0);
        m_ctrl->endBandSelection(0, -1);
    }
    m_pressed = false;
}

void PhotoGrid::mouseUngrabEvent() {
    endBand();
    m_pressed = false;
}

// Presses on cards and headers go to them (clicks, buttons); a drag that starts
// on one is taken over here for the rubber band, as Flickable takes over a drag
bool PhotoGrid::childMouseEventFilter(QQuickItem *item, QEvent *event) {
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        m_momentum.stop();
        if (mouse->button() == Qt::LeftButton) {
            beginPress(mapFromItem(item, mouse->position()), mouse->modifiers());
        }
        return false;
    }
    case QEvent::MouseMove: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (!(mouse->buttons() & Qt::LeftButton) || m_banding) {
            return false;
        }
        if (movePress(mapFromItem(item, mouse->position()))) {
            grabMouse();
            return true;
        }
        return false;
    }
    case QEvent::MouseButtonRelease:
        if (!m_banding) {
            m_pressed = false;
        }
        return false;
    default:
        return false;
    }
}

// ── Clicks from the delegates ────────────────────────────────────────────────

void PhotoGrid::photoClicked(int index, int button, int modifiers) {
    if (!m_ctrl) {
        return;
    }
    m_ctrl->takeKeyboard();
    holdCamera(); // never move what is being clicked
    if (button == Qt::RightButton) {
        if (m_ctrl->isPhotoSelected(index)) {
            m_ctrl->focusPhoto(index); // the selection stays, the prime focus comes
        } else {
            m_ctrl->clickPhoto(index, 0);
        }
        emit photoMenuRequested(index, photoPath(index), 0, 0, true);
        return;
    }
    m_ctrl->clickPhoto(index, clickModeFor(modifiers));
}

void PhotoGrid::photoActivated(int index) {
    QTimer::singleShot(0, this, [this, index] {
        if (m_ctrl) {
            m_ctrl->openPhotoAt(index);
        }
    });
}

void PhotoGrid::folderClicked(const QString &path, int button, int modifiers) {
    if (!m_ctrl) {
        return;
    }
    m_ctrl->takeKeyboard();
    holdCamera();
    if (button == Qt::RightButton) {
        if (m_ctrl->isFolderSelected(path)) {
            m_ctrl->focusFolder(path);
        } else {
            m_ctrl->clickFolder(path, 0);
        }
        const auto s = m_sectionOf.constFind(path);
        const bool root = s != m_sectionOf.cend() && m_sections[*s].isRoot;
        const bool collapsed = s != m_sectionOf.cend() && m_sections[*s].collapsed;
        const bool flattened = s != m_sectionOf.cend() && m_sections[*s].flattened;
        emit folderMenuRequested(path, root, collapsed, flattened, 0, 0, true);
        return;
    }
    m_ctrl->clickFolder(path, clickModeFor(modifiers));
}

void PhotoGrid::folderActivated(const QString &path) {
    const auto s = m_sectionOf.constFind(path);
    if (s != m_sectionOf.cend() && !m_sections[*s].isRoot && !path.isEmpty()) {
        openFolder(path);
    } else {
        toggleCollapsed(path);
    }
}

void PhotoGrid::toggleCollapsed(const QString &path) {
    if (m_ctrl) {
        m_ctrl->takeKeyboard();
    }
    QTimer::singleShot(0, this, [this, path] {
        if (m_ctrl) {
            m_ctrl->toggleFolderCollapsed(path);
        }
    });
}

QString PhotoGrid::firstChipPath() const {
    for (const Section &s : m_sections) {
        if (s.chips()) {
            return s.chipPaths.first();
        }
    }
    return {};
}

void PhotoGrid::openFolder(const QString &path) {
    if (m_ctrl) {
        m_ctrl->takeKeyboard();
    }
    QTimer::singleShot(0, this, [this, path] {
        if (m_ctrl) {
            m_ctrl->openDirectory(path);
        }
    });
}

void PhotoGrid::togglePhotoSelected(int index) {
    if (m_ctrl) {
        m_ctrl->takeKeyboard();
        holdCamera(); // never move what is being clicked
        m_ctrl->togglePhotoSelection(index);
    }
}

void PhotoGrid::toggleFolderSelected(const QString &path) {
    if (m_ctrl) {
        m_ctrl->takeKeyboard();
        holdCamera();
        m_ctrl->toggleFolderSelection(path);
    }
}

void PhotoGrid::openContextMenu() {
    if (!m_ctrl) {
        return;
    }
    if (m_needLayout) {
        layout();
    }
    const QRectF rect = cursorRect();
    const int index = m_ctrl->cursorPhotoIndex();
    if (!rect.isNull() && index >= 0) {
        emit photoMenuRequested(index, photoPath(index), rect.center().x(),
                                std::clamp(rect.center().y() - m_position, 0.0, height()), false);
        return;
    }
    if (!rect.isNull()) {
        const auto s = m_sectionOf.constFind(m_ctrl->cursorFolderPath());
        const Section &section = m_sections[*s];
        emit folderMenuRequested(section.folderPath, section.isRoot, section.collapsed, section.flattened,
                                 m_gridUnit * 6, std::clamp(rect.bottom() - m_position, 0.0, height()), false);
        return;
    }
    emit emptyMenuRequested(width() / 2, height() / 2, false);
}

// ── Minimap ──────────────────────────────────────────────────────────────────

PhotoMinimap::PhotoMinimap(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setCursor(Qt::PointingHandCursor);
    connect(this, &QQuickItem::widthChanged, this, &PhotoMinimap::repaintLater);
    connect(this, &QQuickItem::heightChanged, this, &PhotoMinimap::repaintLater);
    connect(this, &PhotoMinimap::colorsChanged, this, &PhotoMinimap::repaintLater);
}

void PhotoMinimap::setGrid(PhotoGrid *grid) {
    if (grid == m_grid) {
        return;
    }
    if (m_grid) {
        disconnect(m_grid, nullptr, this, nullptr);
    }
    m_grid = grid;
    if (grid) {
        connect(grid, &PhotoGrid::layoutChanged, this, &PhotoMinimap::repaintLater);
        connect(grid, &PhotoGrid::resizingChanged, this, &PhotoMinimap::repaintLater);
        connect(grid, &PhotoGrid::selectionStateChanged, this, &PhotoMinimap::selectionLater);
        connect(grid, &PhotoGrid::positionChanged, this, &PhotoMinimap::lensChanged);
        connect(grid, &PhotoGrid::layoutChanged, this, &PhotoMinimap::lensChanged);
        connect(grid, &QQuickItem::heightChanged, this, &PhotoMinimap::lensChanged);
    }
    emit gridChanged();
    repaintLater();
}

// Nothing is rebuilt while sizes are in motion; it is once they settle
void PhotoMinimap::repaintLater() {
    m_baseDirty = true;
    m_selectionDirty = true;
    if (!m_grid || !m_grid->resizing()) {
        update();
    }
}

void PhotoMinimap::selectionLater() {
    m_selectionDirty = true;
    if (!m_grid || !m_grid->resizing()) {
        update();
    }
}

// Map pixels per content pixel: the whole overview fits, but short content is
// not stretched (as in Kate)
qreal PhotoMinimap::mapScale() const {
    if (!m_grid) {
        return 1;
    }
    return std::min(width() / std::max<qreal>(1, m_grid->width()),
                    height() / std::max<qreal>(1, m_grid->contentHeight()));
}

qreal PhotoMinimap::lensHeight() const {
    if (!m_grid) {
        return 0;
    }
    const qreal mapHeight = m_grid->contentHeight() * mapScale();
    return std::min(mapHeight, std::max<qreal>(22, m_grid->viewportHeight() * mapScale()));
}

qreal PhotoMinimap::lensTravel() const {
    return m_grid ? std::max<qreal>(0, m_grid->contentHeight() * mapScale() - lensHeight()) : 0;
}

qreal PhotoMinimap::lensY() const {
    if (!m_grid || m_grid->maximum() <= 0) {
        return 0;
    }
    return m_grid->position() / m_grid->maximum() * lensTravel();
}

qreal PhotoMinimap::positionForLens(qreal y) const {
    return lensTravel() > 0 ? y / lensTravel() * m_grid->maximum() : 0;
}

namespace {

// Rectangles as coloured triangles, drawn in a single call
class RectBatch {
public:
    void add(const QRectF &r, const QColor &c) {
        if (r.width() <= 0 || r.height() <= 0) {
            return;
        }
        const uchar red = c.red() * c.alphaF(), green = c.green() * c.alphaF(), blue = c.blue() * c.alphaF(),
                    alpha = c.alpha(); // premultiplied, as the material expects
        const float l = r.left(), t = r.top(), rt = r.right(), b = r.bottom();
        for (const auto &[x, y] : {std::pair{l, t}, {rt, t}, {l, b}, {rt, t}, {rt, b}, {l, b}}) {
            QSGGeometry::ColoredPoint2D p;
            p.set(x, y, red, green, blue, alpha);
            m_points.append(p);
        }
    }
    void outline(const QRectF &r, const QColor &c) {
        add(QRectF(r.left(), r.top(), r.width(), 1), c);
        add(QRectF(r.left(), r.bottom() - 1, r.width(), 1), c);
        add(QRectF(r.left(), r.top(), 1, r.height()), c);
        add(QRectF(r.right() - 1, r.top(), 1, r.height()), c);
    }
    void writeTo(QSGGeometryNode *node) const {
        QSGGeometry *geometry = node->geometry();
        geometry->allocate(int(m_points.size()));
        std::copy(m_points.cbegin(), m_points.cend(), geometry->vertexDataAsColoredPoint2D());
        node->markDirty(QSGNode::DirtyGeometry);
    }

private:
    QVector<QSGGeometry::ColoredPoint2D> m_points;
};

QSGGeometryNode *makeLayer() {
    auto *node = new QSGGeometryNode;
    auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
    geometry->setDrawingMode(QSGGeometry::DrawTriangles);
    node->setGeometry(geometry);
    node->setFlag(QSGNode::OwnsGeometry);
    node->setMaterial(new QSGVertexColorMaterial);
    node->setFlag(QSGNode::OwnsMaterial);
    return node;
}

QColor withAlpha(QColor c, qreal a) {
    c.setAlphaF(a);
    return c;
}

} // namespace

// Called on the render thread while the GUI thread waits, so reading the grid is safe
QSGNode *PhotoMinimap::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    QSGNode *root = old;
    if (!root) {
        root = new QSGNode;
        root->appendChildNode(makeLayer()); // tiles
        root->appendChildNode(makeLayer()); // selection and cursor
        m_baseDirty = m_selectionDirty = true;
    }
    auto *base = static_cast<QSGGeometryNode *>(root->childAtIndex(0));
    auto *marks = static_cast<QSGGeometryNode *>(root->childAtIndex(1));
    if (!m_grid || !m_grid->bridge() || (!m_baseDirty && !m_selectionDirty)) {
        return root;
    }
    BridgeController *ctrl = m_grid->bridge();
    const QVector<PhotoGrid::MapRow> rows = m_grid->mapRows();
    const qreal scale = mapScale();
    const qreal inner = width() - 6;
    const int columns = std::max(1, m_grid->columns());
    const qreal gap = 1.5;
    const qreal tile = std::max<qreal>(2, (inner - gap * (columns - 1)) / columns);
    auto headerRect = [&](const PhotoGrid::MapRow &row) {
        const qreal h = row.height * scale;
        return QRectF(3, row.y * scale + h * 0.35, inner, std::max<qreal>(1, h * 0.45));
    };
    auto tileRect = [&](const PhotoGrid::MapRow &row, int c) {
        return QRectF(3 + c * (tile + gap), row.y * scale, tile, std::max<qreal>(1, row.height * scale * 0.82));
    };

    if (m_baseDirty) {
        RectBatch batch;
        const QColor photo = withAlpha(m_text, 0.28);
        const QColor header = withAlpha(m_highlight, 0.65);
        const QColor collapsed = withAlpha(m_neutral, 0.7);
        for (const PhotoGrid::MapRow &row : rows) {
            if (row.header) {
                batch.add(headerRect(row), row.collapsed ? collapsed : header);
            } else {
                for (int c = 0; c < row.count; ++c) {
                    batch.add(tileRect(row, c), photo);
                }
            }
        }
        batch.writeTo(base);
        m_baseDirty = false;
    }
    if (m_selectionDirty) {
        RectBatch batch;
        const int cursor = ctrl->cursorPhotoIndex();
        const QString cursorFolder = ctrl->cursorFolderPath();
        const bool anySelected = ctrl->selectedCount() > 0;
        for (const PhotoGrid::MapRow &row : rows) {
            bool current;
            if (row.header) {
                current = cursor < 0 && cursorFolder == row.folderPath;
                if (anySelected && ctrl->isFolderSelected(row.folderPath)) {
                    batch.add(headerRect(row), m_highlight);
                }
            } else {
                current = cursor >= row.first && cursor < row.first + row.count;
                for (int c = 0; anySelected && c < row.count; ++c) {
                    if (ctrl->isPhotoSelected(row.first + c)) {
                        batch.add(tileRect(row, c), m_highlight);
                    }
                }
            }
            if (current) {
                const qreal h = row.height * scale;
                batch.outline(QRectF(1, row.y * scale, width() - 2, std::max<qreal>(2, h)), m_highlight);
            }
        }
        batch.writeTo(marks);
        m_selectionDirty = false;
    }
    return root;
}

void PhotoMinimap::updateHover(qreal y) {
    QString heading;
    if (m_grid && y <= m_grid->contentHeight() * mapScale()) {
        const qreal logical = y / mapScale();
        const QVector<PhotoGrid::MapRow> rows = m_grid->mapRows();
        for (const PhotoGrid::MapRow &row : rows) {
            if (row.y <= logical) {
                heading = row.label;
            } else {
                break;
            }
        }
    }
    m_hoverY = y;
    if (heading != m_hoverHeading) {
        m_hoverHeading = heading;
    }
    emit hoverChanged();
}

// Grabbing the lens drags it from where it is; pressing elsewhere glides there and
// the drag continues from the lens's middle
void PhotoMinimap::mousePressEvent(QMouseEvent *event) {
    if (!m_grid) {
        return;
    }
    event->accept();
    if (m_grid->bridge()) {
        m_grid->bridge()->takeKeyboard();
    }
    const qreal y = event->position().y();
    m_pressY = y;
    const bool onLens = y >= lensY() && y <= lensY() + lensHeight();
    m_dragging = onLens;
    m_grab = onLens ? y - lensY() : lensHeight() / 2;
    m_pressed = true;
    setCursor(Qt::ClosedHandCursor);
    emit pressedChanged();
    if (onLens) {
        m_grid->jumpTo(m_grid->position());
    } else {
        m_grid->smoothTo(positionForLens(y - m_grab));
    }
}

void PhotoMinimap::mouseMoveEvent(QMouseEvent *event) {
    const qreal y = event->position().y();
    updateHover(y);
    if (!m_dragging && std::abs(y - m_pressY) > 3) {
        m_dragging = true;
    }
    if (m_dragging && m_grid) {
        m_grid->jumpTo(positionForLens(y - m_grab));
    }
}

void PhotoMinimap::mouseReleaseEvent(QMouseEvent *) {
    m_pressed = false;
    m_dragging = false;
    setCursor(Qt::PointingHandCursor);
    emit pressedChanged();
}

void PhotoMinimap::hoverMoveEvent(QHoverEvent *event) {
    updateHover(event->position().y());
}

void PhotoMinimap::hoverLeaveEvent(QHoverEvent *) {
    m_hoverHeading.clear();
    emit hoverChanged();
}

void PhotoMinimap::wheelEvent(QWheelEvent *event) {
    if (m_grid) {
        m_grid->wheelFrom(event);
    }
}
