#include "photoview.h"

#include <QCursor>
#include <QImage>
#include <QQuickWindow>
#include <QSGFlatColorMaterial>
#include <QSGGeometryNode>
#include <QSGOpaqueTextureMaterial>
#include <QSGTexture>

#include <algorithm>
#include <cmath>
#include <memory>

#include "bridge.h"

namespace {

const qreal kZoomSteps[] = {0.25, 0.33, 0.5, 0.67, 1, 1.5, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 128};
constexpr int kCheckerCell = 12;

// Owns its texture, so that both go away together on the render thread
struct CheckerNode : QSGGeometryNode {
    std::unique_ptr<QSGTexture> texture;
};

} // namespace

// The one-pixel grid over a photo enlarged six times or more, above the photo
class PixelGridLayer : public QQuickItem {
public:
    explicit PixelGridLayer(PhotoView *view) : QQuickItem(view), m_view(view) {
        setFlag(ItemHasContents, true);
        setZ(10);
    }

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        auto *node = static_cast<QSGGeometryNode *>(old);
        if (!node) {
            node = new QSGGeometryNode;
            auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
            geometry->setDrawingMode(QSGGeometry::DrawLines);
            geometry->setLineWidth(1);
            node->setGeometry(geometry);
            node->setFlag(QSGNode::OwnsGeometry);
            auto *material = new QSGFlatColorMaterial;
            material->setColor(QColor(180, 200, 230, 77));
            node->setMaterial(material);
            node->setFlag(QSGNode::OwnsMaterial);
        }
        QVector<QPointF> points;
        const qreal step = m_view->effectiveScale();
        if (m_view->showGrid()) {
            const qreal x0 = m_view->imageX();
            const qreal y0 = m_view->imageY();
            const qreal left = std::max<qreal>(0, x0);
            const qreal top = std::max<qreal>(0, y0);
            const qreal right = std::min(width(), x0 + m_view->scaledWidth());
            const qreal bottom = std::min(height(), y0 + m_view->scaledHeight());
            if (right > left && bottom > top) {
                const int firstCol = std::max(0, int(std::ceil((left - x0) / step)));
                const int lastCol = std::min(m_view->nativeWidth(), int(std::floor((right - x0) / step)));
                const int firstRow = std::max(0, int(std::ceil((top - y0) / step)));
                const int lastRow = std::min(m_view->nativeHeight(), int(std::floor((bottom - y0) / step)));
                for (int c = firstCol; c <= lastCol; ++c) {
                    const qreal x = std::round(x0 + c * step) + 0.5;
                    points << QPointF(x, top) << QPointF(x, bottom);
                }
                for (int r = firstRow; r <= lastRow; ++r) {
                    const qreal y = std::round(y0 + r * step) + 0.5;
                    points << QPointF(left, y) << QPointF(right, y);
                }
            }
        }
        QSGGeometry *geometry = node->geometry();
        geometry->allocate(int(points.size()));
        QSGGeometry::Point2D *v = geometry->vertexDataAsPoint2D();
        for (const QPointF &p : std::as_const(points)) {
            (v++)->set(float(p.x()), float(p.y()));
        }
        node->markDirty(QSGNode::DirtyGeometry);
        return node;
    }

private:
    PhotoView *m_view;
};

PhotoView::PhotoView(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    m_grid = new PixelGridLayer(this);
    m_clock.start();
    m_wheelSettle.setSingleShot(true);
    m_wheelSettle.setInterval(160);
    connect(&m_wheelSettle, &QTimer::timeout, this, [this] { settleNearest(m_wheelStart, m_wheelAnchor); });
    m_swipeReset.setSingleShot(true);
    m_swipeReset.setInterval(220);
    connect(&m_swipeReset, &QTimer::timeout, this, [this] {
        m_swipe = 0;
        m_swipeDone = false;
    });
    connect(this, &PhotoView::viewChanged, this, &PhotoView::updateCursor);
    updateCursor();
}

QObject *PhotoView::controller() const {
    return m_ctrl;
}

void PhotoView::setController(QObject *object) {
    auto *ctrl = qobject_cast<BridgeController *>(object);
    if (ctrl == m_ctrl) {
        return;
    }
    if (m_ctrl) {
        disconnect(m_ctrl, nullptr, this, nullptr);
    }
    m_ctrl = ctrl;
    if (ctrl) {
        connect(ctrl, &BridgeController::zoomChanged, this, &PhotoView::changed);
        connect(ctrl, &BridgeController::panChanged, this, &PhotoView::changed);
        connect(ctrl, &BridgeController::currentIndexChanged, this, &PhotoView::changed);
        connect(ctrl, &BridgeController::pixelGridChanged, this, &PhotoView::changed);
        connect(ctrl, &BridgeController::viewerZoomStepRequested, this, [this](double multiplier) {
            zoomStep(multiplier > 1 ? 1 : -1, QPointF(width() / 2, height() / 2));
        });
        connect(ctrl, &BridgeController::viewerPanRequested, this, [this](int dx, int dy) { panBy(dx, dy); });
        connect(ctrl, &BridgeController::viewerPanKey, this,
                [this](int dx, int dy, int key) { panKeyDown(QPointF(dx, dy), key); });
        connect(ctrl, &BridgeController::viewerPanKeyReleased, this, &PhotoView::panKeyUp);
    }
    emit controllerChanged();
    changed();
}

void PhotoView::setSourceWidth(int w) {
    if (w != m_sourceWidth) {
        m_sourceWidth = w;
        changed();
    }
}

void PhotoView::setSourceHeight(int h) {
    if (h != m_sourceHeight) {
        m_sourceHeight = h;
        changed();
    }
}

void PhotoView::setImageReady(bool ready) {
    if (ready != m_imageReady) {
        m_imageReady = ready;
        changed();
    }
}

// Everything derived from the controller's zoom and pan, and the item's size
void PhotoView::changed() {
    emit viewChanged();
    update();
    m_grid->setSize(size());
    m_grid->update();
}

// ── Geometry ─────────────────────────────────────────────────────────────────

int PhotoView::nativeWidth() const {
    return m_sourceWidth > 0 ? m_sourceWidth : std::max(1, m_ctrl ? m_ctrl->currentImageWidth() : 1);
}

int PhotoView::nativeHeight() const {
    return m_sourceHeight > 0 ? m_sourceHeight : std::max(1, m_ctrl ? m_ctrl->currentImageHeight() : 1);
}

qreal PhotoView::fitScale() const {
    return std::min(std::max<qreal>(1, width()) / nativeWidth(), std::max<qreal>(1, height()) / nativeHeight());
}

qreal PhotoView::effectiveScale() const {
    return m_ctrl && m_ctrl->zoomMode() == QStringLiteral("explicit") ? m_ctrl->zoomFactor() : fitScale();
}

int PhotoView::imageX() const {
    const qreal w = scaledWidth();
    if (w <= width()) {
        return int(std::lround((width() - w) / 2));
    }
    const qreal raw = width() / 2 - (m_ctrl ? m_ctrl->panNormX() : 0.5) * w;
    return int(std::lround(std::clamp(raw, width() - w, 0.0)));
}

int PhotoView::imageY() const {
    const qreal h = scaledHeight();
    if (h <= height()) {
        return int(std::lround((height() - h) / 2));
    }
    const qreal raw = height() / 2 - (m_ctrl ? m_ctrl->panNormY() : 0.5) * h;
    return int(std::lround(std::clamp(raw, height() - h, 0.0)));
}

bool PhotoView::showGrid() const {
    return isVisible() && m_ctrl && m_ctrl->showPixelGrid() && effectiveScale() >= 6.0;
}

void PhotoView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        changed();
    }
}

void PhotoView::itemChange(ItemChange change, const ItemChangeData &value) {
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange && value.window) {
        connect(value.window, &QQuickWindow::afterAnimating, this, &PhotoView::onFrame);
    }
    if (change == ItemVisibleHasChanged) {
        changed();
    }
}

void PhotoView::updateCursor() {
    if (m_dragging) {
        setCursor(Qt::ClosedHandCursor);
    } else if (scaledWidth() > width() || scaledHeight() > height()) {
        setCursor(Qt::OpenHandCursor);
    } else {
        setCursor(Qt::CrossCursor);
    }
}

// ── Zoom and Pan ─────────────────────────────────────────────────────────────

qreal PhotoView::clampNorm(qreal norm, qreal viewport, qreal scaled) const {
    if (scaled <= viewport) {
        return 0.5;
    }
    const qreal low = std::min(0.5, viewport / 2 / scaled);
    const qreal high = std::max(0.5, 1.0 - viewport / 2 / scaled);
    return std::clamp(norm, low, high);
}

void PhotoView::panBy(qreal dx, qreal dy) {
    if (!m_ctrl) {
        return;
    }
    const qreal w = scaledWidth();
    const qreal h = scaledHeight();
    const qreal nx = w > width() ? clampNorm((width() / 2 - (imageX() + dx)) / w, width(), w) : 0.5;
    const qreal ny = h > height() ? clampNorm((height() / 2 - (imageY() + dy)) / h, height(), h) : 0.5;
    m_ctrl->setPanNorm(nx, ny);
}

// Zooms to an exact scale, keeping the point under the anchor still
void PhotoView::zoomTo(qreal scale, QPointF anchor) {
    if (!m_ctrl) {
        return;
    }
    const qreal oldW = scaledWidth();
    const qreal oldH = scaledHeight();
    const qreal u = oldW > 0 ? std::clamp((anchor.x() - imageX()) / oldW, 0.0, 1.0) : 0.5;
    const qreal v = oldH > 0 ? std::clamp((anchor.y() - imageY()) / oldH, 0.0, 1.0) : 0.5;
    m_ctrl->setZoomRaw(scale);
    const qreal w = nativeWidth() * scale;
    const qreal h = nativeHeight() * scale;
    m_ctrl->setPanNorm(clampNorm((width() / 2 - (anchor.x() - u * w)) / w, width(), w),
                       clampNorm((height() / 2 - (anchor.y() - v * h)) / h, height(), h));
}

void PhotoView::easeTo(qreal scale, QPointF anchor, bool toFit) {
    m_settle = {true, effectiveScale(), scale, anchor, toFit, m_clock.elapsed()};
    requestFrames();
}

// The neighbouring step above or below; "fit" counts as a step of its own
void PhotoView::zoomStep(int direction, QPointF anchor) {
    const qreal from = m_settle.running ? m_settle.to : effectiveScale();
    QVector<qreal> steps(std::begin(kZoomSteps), std::end(kZoomSteps));
    steps.append(fitScale());
    std::sort(steps.begin(), steps.end());
    qreal next = -1;
    if (direction > 0) {
        for (qreal s : steps) {
            if (s > from * 1.01) {
                next = s;
                break;
            }
        }
    } else {
        for (auto it = steps.crbegin(); it != steps.crend(); ++it) {
            if (*it < from * 0.99) {
                next = *it;
                break;
            }
        }
    }
    if (next > 0) {
        easeTo(next, anchor, next == fitScale());
    }
}

// After continuous zooming: ease to the nearest step. Fit is a step of its own,
// and the floor when zooming out from above it (small images may sit below it).
void PhotoView::settleNearest(qreal startScale, QPointF anchor) {
    const qreal scale = effectiveScale();
    const qreal fit = fitScale();
    qreal nearest = fit;
    if (!(startScale >= fit * 0.99 && scale <= fit * 1.1)) {
        for (qreal step : kZoomSteps) {
            if (std::abs(std::log(step / scale)) < std::abs(std::log(nearest / scale))) {
                nearest = step;
            }
        }
    }
    easeTo(nearest, anchor, nearest == fit);
}

void PhotoView::startPinch() {
    m_settle.running = false;
    m_momentum.stop();
    m_pinchStart = effectiveScale();
}

void PhotoView::pinchTo(qreal scale, qreal x, qreal y) {
    m_pinchCenter = QPointF(x, y);
    const qreal floor = std::min(0.25, fitScale() * 0.5);
    zoomTo(std::clamp(m_pinchStart * scale, floor, 128.0), m_pinchCenter);
}

void PhotoView::endPinch(qreal x, qreal y) {
    settleNearest(m_pinchStart, QPointF(x, y));
}

// ── Frames ───────────────────────────────────────────────────────────────────

void PhotoView::requestFrames() {
    if (window()) {
        window()->update();
    }
}

// ── Held pan keys ────────────────────────────────────────────────────────────

namespace {
constexpr qreal kPanSpeed = 800;     // px/s while a key is held
constexpr qreal kPanRamp = 0.040;    // s to get up to speed
constexpr qreal kPanStop = 0.055;    // s to come to rest after letting go
constexpr qint64 kTapWindow = 180;   // ms: a press shorter than this is a single step
constexpr qint64 kTapEase = 140;     // ms to settle on that step
} // namespace

void PhotoView::panKeyDown(QPointF step, int key) {
    if (m_panKeys.contains(key)) {
        return; // the key repeating: it is already moving the view
    }
    const qint64 now = m_clock.elapsed();
    const bool gliding = m_panActive && !m_panSettling && m_panKeys.isEmpty();
    if (!m_panActive || m_panSettling || gliding) {
        // A new gesture begins where the view is; a glide in progress carries its speed on
        m_panPos = m_panApplied = QPointF();
        m_panStep = QPointF();
        m_panStart = now;
        m_panSettling = false;
        if (!gliding) {
            m_panVel = QPointF();
        }
    }
    m_panKeys.insert(key, step);
    m_panStep += step;
    m_panActive = true;
    requestFrames();
}

void PhotoView::panKeyUp(int key) {
    if (key == 0) {
        // Everything let go at once (the window lost the keyboard)
        m_panKeys.clear();
        key = -1;
    } else if (m_panKeys.remove(key) == 0) {
        return;
    }
    if (!m_panKeys.isEmpty() || !m_panActive) {
        return;
    }
    const qint64 now = m_clock.elapsed();
    if (now - m_panStart < kTapWindow) {
        // Let go at once: the view lerps to a single step from where the gesture began
        m_panSettling = true;
        m_panSettleFrom = m_panPos;
        m_panSettleStart = now;
        m_panVel = QPointF();
    }
    requestFrames();
}

void PhotoView::stepPan(qreal dt, qint64 now) {
    if (!m_panActive) {
        return;
    }
    if (m_panSettling) {
        const qreal t = std::min(1.0, (now - m_panSettleStart) / qreal(kTapEase));
        const qreal eased = 1 - std::pow(1 - t, 3);
        m_panPos = m_panSettleFrom + (m_panStep - m_panSettleFrom) * eased;
        if (t >= 1) {
            m_panActive = m_panSettling = false;
        }
    } else {
        QPointF direction;
        for (const QPointF &step : std::as_const(m_panKeys)) {
            const qreal length = std::hypot(step.x(), step.y());
            if (length > 0) {
                direction += step / length;
            }
        }
        const qreal length = std::hypot(direction.x(), direction.y());
        if (length > 1) {
            direction /= length; // a diagonal is no faster
        }
        const bool held = !m_panKeys.isEmpty();
        const QPointF target = direction * kPanSpeed;
        m_panVel += (target - m_panVel) * (1 - std::exp(-dt / (held ? kPanRamp : kPanStop)));
        m_panPos += m_panVel * dt;
        if (!held && std::hypot(m_panVel.x(), m_panVel.y()) < 8) {
            m_panActive = false;
            m_panVel = QPointF();
        }
    }
    const QPointF delta = m_panPos - m_panApplied;
    m_panApplied = m_panPos;
    if (!delta.isNull()) {
        panBy(delta.x(), delta.y());
    }
}

void PhotoView::onFrame() {
    if (!m_settle.running && !m_momentum.running() && !m_panActive) {
        m_lastFrame = -1;
        return;
    }
    const qint64 now = m_clock.elapsed();
    const qreal dt = m_lastFrame < 0 ? 1.0 / 120 : std::min(0.05, (now - m_lastFrame) / 1000.0);
    m_lastFrame = now;
    if (m_settle.running) {
        const qreal t = std::min(1.0, (now - m_settle.start) / qreal(std::max(1, m_animationDuration)));
        const qreal eased = 1 - std::pow(1 - t, 3); // OutCubic, as Kirigami's animations
        zoomTo(m_settle.from + (m_settle.to - m_settle.from) * eased, m_settle.anchor);
        if (t >= 1) {
            m_settle.running = false;
            if (m_ctrl) {
                if (m_settle.toFit) {
                    m_ctrl->resetZoomToFit();
                } else {
                    m_ctrl->setExplicitZoom(m_settle.to);
                }
            }
        }
    }
    const QPointF glide = m_momentum.step(dt);
    if (!glide.isNull()) {
        panBy(glide.x(), glide.y());
    }
    stepPan(dt, now);
    requestFrames();
}

// ── Input ────────────────────────────────────────────────────────────────────

void PhotoView::mousePressEvent(QMouseEvent *event) {
    if (m_ctrl) {
        m_ctrl->takeKeyboard(); // a click on the picture takes the keyboard from wherever it was
    }
    m_momentum.stop();
    if (event->button() == Qt::RightButton) {
        emit contextMenuRequested();
        return;
    }
    m_dragging = true;
    m_last = event->position();
    updateCursor();
}

void PhotoView::mouseMoveEvent(QMouseEvent *event) {
    if (m_dragging && (event->buttons() & (Qt::LeftButton | Qt::MiddleButton))) {
        const QPointF delta = event->position() - m_last;
        m_last = event->position();
        panBy(delta.x(), delta.y());
    }
    updateHover(event->position());
}

void PhotoView::mouseReleaseEvent(QMouseEvent *) {
    m_dragging = false;
    updateCursor();
}

void PhotoView::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && m_ctrl) {
        QTimer::singleShot(0, m_ctrl, [ctrl = m_ctrl] {
            if (ctrl) {
                ctrl->closeViewer();
            }
        });
    }
}

void PhotoView::hoverMoveEvent(QHoverEvent *event) {
    updateHover(event->position());
}

void PhotoView::hoverLeaveEvent(QHoverEvent *) {
    clearHover();
}

void PhotoView::wheelEvent(QWheelEvent *event) {
    event->accept();
    const QPointF at = event->position();
    const bool touchpad = Momentum::isTouchpad(event);
    if (touchpad && !(event->modifiers() & Qt::ControlModifier)) {
        touchpadScroll(event);
    } else if (touchpad && event->angleDelta().y() != 0) {
        // Ctrl + two fingers: continuous, settling once the fingers pause
        if (!m_wheelSettle.isActive()) {
            m_wheelStart = effectiveScale();
        }
        m_settle.running = false;
        m_wheelAnchor = at;
        zoomTo(std::clamp(effectiveScale() * std::pow(2.0, event->angleDelta().y() / 240.0), 0.05, 128.0), at);
        m_wheelSettle.start();
    } else if (event->angleDelta().y() != 0) {
        // Each wheel notch eases to the next step
        zoomStep(event->angleDelta().y() > 0 ? 1 : -1, at);
    }
    updateHover(at);
}

// Two-finger scrolling pans a zoomed photo; on one that fits, a sideways swipe
// goes to the previous or next photo (once per swipe)
void PhotoView::touchpadScroll(QWheelEvent *event) {
    if (scaledWidth() > width() + 1 || scaledHeight() > height() + 1) {
        const QPointF moved = m_momentum.feed(event);
        if (!moved.isNull()) {
            panBy(moved.x(), moved.y());
        }
        if (m_momentum.running()) {
            requestFrames();
        }
        return;
    }
    m_momentum.stop();
    const QPointF d = event->pixelDelta();
    m_swipeReset.start();
    if (m_swipeDone || std::abs(d.x()) < std::abs(d.y()) || !m_ctrl) {
        return;
    }
    m_swipe += d.x();
    if (std::abs(m_swipe) > m_gridUnit * 5) {
        m_swipeDone = true;
        if (m_swipe > 0) {
            m_ctrl->moveLeft(0);
        } else {
            m_ctrl->moveRight(0);
        }
    }
}

void PhotoView::updateHover(QPointF point) {
    const qreal scale = effectiveScale();
    if (!isVisible() || !m_ctrl || scale <= 0) {
        clearHover();
        return;
    }
    const int px = int(std::floor((point.x() - imageX()) / scale));
    const int py = int(std::floor((point.y() - imageY()) / scale));
    if (px < 0 || py < 0 || px >= nativeWidth() || py >= nativeHeight()) {
        clearHover();
        return;
    }
    const QString hex = m_ctrl->samplePixelColor(px, py);
    m_swatch = hex.size() >= 7 ? hex.left(7) : QString();
    m_pixelInfo = QStringLiteral("(%1, %2)").arg(px).arg(py) + (hex.isEmpty() ? QString() : QLatin1Char(' ') + hex);
    emit hoverChanged();
}

void PhotoView::clearHover() {
    if (!m_pixelInfo.isEmpty() || !m_swatch.isEmpty()) {
        m_pixelInfo.clear();
        m_swatch.clear();
        emit hoverChanged();
    }
}

// ── Drawing: the transparency checkerboard under the photo ───────────────────

QSGNode *PhotoView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    auto *node = static_cast<CheckerNode *>(old);
    if (!node) {
        node = new CheckerNode;
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4);
        geometry->setDrawingMode(QSGGeometry::DrawTriangleStrip);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        // One repeating 2x2 tile of the checker pattern, never filtered
        QImage tile(kCheckerCell * 2, kCheckerCell * 2, QImage::Format_RGB32);
        for (int y = 0; y < tile.height(); ++y) {
            for (int x = 0; x < tile.width(); ++x) {
                const bool alt = ((x / kCheckerCell) + (y / kCheckerCell)) & 1;
                tile.setPixel(x, y, alt ? qRgb(0x26, 0x2a, 0x33) : qRgb(0x1c, 0x1f, 0x25));
            }
        }
        QSGTexture *texture = window()->createTextureFromImage(tile);
        texture->setHorizontalWrapMode(QSGTexture::Repeat);
        texture->setVerticalWrapMode(QSGTexture::Repeat);
        texture->setFiltering(QSGTexture::Nearest);
        auto *material = new QSGOpaqueTextureMaterial;
        material->setTexture(texture);
        material->setHorizontalWrapMode(QSGTexture::Repeat);
        material->setVerticalWrapMode(QSGTexture::Repeat);
        material->setFiltering(QSGTexture::Nearest);
        node->setMaterial(material);
        node->setFlag(QSGNode::OwnsMaterial);
        node->texture.reset(texture);
    }
    // Only where the photo is, clipped to the view; the pattern is fixed to the screen
    QRectF area;
    if (m_imageReady) {
        area = QRectF(imageX(), imageY(), scaledWidth(), scaledHeight()).intersected(boundingRect());
        area = QRectF(QPointF(std::max<qreal>(0, area.left()), std::max<qreal>(0, area.top())),
                      QPointF(std::ceil(area.right()), std::ceil(area.bottom())));
    }
    const qreal period = kCheckerCell * 2;
    QSGGeometry::TexturedPoint2D *v = node->geometry()->vertexDataAsTexturedPoint2D();
    auto corner = [&](qreal x, qreal y) {
        (v++)->set(float(x), float(y), float(x / period), float(y / period));
    };
    corner(area.left(), area.top());
    corner(area.right(), area.top());
    corner(area.left(), area.bottom());
    corner(area.right(), area.bottom());
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}
