#pragma once

// The photo viewer's viewport: where the photo sits and how large, zooming and
// panning with eased steps, touchpad momentum and swipes, the hovered pixel's
// colour, and the transparency checkerboard and pixel grid drawn as scene-graph
// geometry. The photo itself is a QML Image placed at imageX/imageY.

#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "momentum.h"

class BridgeController;
class PixelGridLayer;

class PhotoView : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QObject *controller READ controller WRITE setController NOTIFY controllerChanged FINAL)
    // The photo's own size, once it has loaded
    Q_PROPERTY(int sourceWidth MEMBER m_sourceWidth WRITE setSourceWidth NOTIFY viewChanged FINAL)
    Q_PROPERTY(int sourceHeight MEMBER m_sourceHeight WRITE setSourceHeight NOTIFY viewChanged FINAL)
    Q_PROPERTY(bool imageReady MEMBER m_imageReady WRITE setImageReady NOTIFY viewChanged FINAL)
    Q_PROPERTY(int animationDuration MEMBER m_animationDuration NOTIFY settingsChanged FINAL)
    Q_PROPERTY(qreal gridUnit MEMBER m_gridUnit NOTIFY settingsChanged FINAL)

    Q_PROPERTY(qreal fitScale READ fitScale NOTIFY viewChanged FINAL)
    Q_PROPERTY(qreal effectiveScale READ effectiveScale NOTIFY viewChanged FINAL)
    Q_PROPERTY(int effectivePercent READ effectivePercent NOTIFY viewChanged FINAL)
    Q_PROPERTY(int imageX READ imageX NOTIFY viewChanged FINAL)
    Q_PROPERTY(int imageY READ imageY NOTIFY viewChanged FINAL)
    Q_PROPERTY(qreal scaledWidth READ scaledWidth NOTIFY viewChanged FINAL)
    Q_PROPERTY(qreal scaledHeight READ scaledHeight NOTIFY viewChanged FINAL)
    Q_PROPERTY(QString hoveredPixelInfo READ hoveredPixelInfo NOTIFY hoverChanged FINAL)
    Q_PROPERTY(QString hoveredHexSwatch READ hoveredHexSwatch NOTIFY hoverChanged FINAL)

public:
    explicit PhotoView(QQuickItem *parent = nullptr);

    QObject *controller() const;
    void setController(QObject *controller);
    void setSourceWidth(int width);
    void setSourceHeight(int height);
    void setImageReady(bool ready);

    int nativeWidth() const;
    int nativeHeight() const;
    qreal fitScale() const;
    qreal effectiveScale() const;
    int effectivePercent() const { return std::max(1, int(std::lround(effectiveScale() * 100))); }
    int imageX() const;
    int imageY() const;
    qreal scaledWidth() const { return nativeWidth() * effectiveScale(); }
    qreal scaledHeight() const { return nativeHeight() * effectiveScale(); }
    QString hoveredPixelInfo() const { return m_pixelInfo; }
    QString hoveredHexSwatch() const { return m_swatch; }
    bool showGrid() const;

    // Pinching, from a QML PinchHandler
    Q_INVOKABLE void startPinch();
    Q_INVOKABLE void pinchTo(qreal scale, qreal x, qreal y);
    Q_INVOKABLE void endPinch(qreal x, qreal y);

signals:
    void controllerChanged();
    void viewChanged();
    void settingsChanged();
    void hoverChanged();
    void contextMenuRequested();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    struct Settle {
        bool running = false;
        qreal from = 1;
        qreal to = 1;
        QPointF anchor;
        bool toFit = false;
        qint64 start = 0;
    };

    void changed();
    void updateCursor();
    qreal clampNorm(qreal norm, qreal viewport, qreal scaled) const;
    void panBy(qreal dx, qreal dy);
    void zoomTo(qreal scale, QPointF anchor);
    void easeTo(qreal scale, QPointF anchor, bool toFit);
    void zoomStep(int direction, QPointF anchor);
    void settleNearest(qreal startScale, QPointF anchor);
    void touchpadScroll(QWheelEvent *event);
    void updateHover(QPointF point);
    void clearHover();
    void requestFrames();
    void onFrame();
    void panKeyDown(QPointF step, int key);
    void panKeyUp(int key);
    void stepPan(qreal dt, qint64 now);

    QPointer<BridgeController> m_ctrl;
    PixelGridLayer *m_grid = nullptr;
    int m_sourceWidth = 0;
    int m_sourceHeight = 0;
    bool m_imageReady = false;
    int m_animationDuration = 200;
    qreal m_gridUnit = 18;

    Settle m_settle;
    qreal m_pinchStart = 1;
    QPointF m_pinchCenter;
    QTimer m_wheelSettle;
    qreal m_wheelStart = 1;
    QPointF m_wheelAnchor;
    Momentum m_momentum;
    // Held pan keys move the view like a game character: at once, smoothly, for as long as they
    // are down. A tap shorter than a moment settles on exactly one step.
    QHash<int, QPointF> m_panKeys; // key down -> the step it asks for (screen px)
    QPointF m_panVel;              // px/s
    QPointF m_panPos;              // moved since the gesture began (nominal)
    QPointF m_panApplied;
    QPointF m_panStep;             // the steps of every key pressed in the gesture
    qint64 m_panStart = 0;
    bool m_panActive = false;
    bool m_panSettling = false;    // easing to the single step after a tap
    QPointF m_panSettleFrom;
    qint64 m_panSettleStart = 0;
    qreal m_swipe = 0;
    bool m_swipeDone = false;
    QTimer m_swipeReset;
    QElapsedTimer m_clock;
    qint64 m_lastFrame = -1;

    bool m_dragging = false;
    QPointF m_last;
    QString m_pixelInfo;
    QString m_swatch;
};
