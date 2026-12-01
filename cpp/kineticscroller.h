#pragma once

// Gives a vertical list (a ListView or any Flickable) touchpad momentum. Placed
// over the list: touchpad scrolling follows the fingers and glides on, mouse
// wheels keep the list's own behaviour, and Ctrl+Wheel asks for a zoom step.

#include <QElapsedTimer>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include "momentum.h"

class KineticScroller : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickItem *target READ target WRITE setTarget NOTIFY targetChanged FINAL)

public:
    explicit KineticScroller(QQuickItem *parent = nullptr);

    QQuickItem *target() const { return m_target; }
    void setTarget(QQuickItem *target);

signals:
    void targetChanged();
    // Ctrl+Wheel, one step per notch
    void zoomRequested(int steps);

protected:
    void wheelEvent(QWheelEvent *event) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // Scrolls the list; false once it is at an end
    bool scrollBy(qreal dy);
    void onFrame();

    QPointer<QQuickItem> m_target;
    Momentum m_momentum;
    QElapsedTimer m_clock;
    qint64 m_lastFrame = -1;
    qreal m_zoomPending = 0;
};
