#include "kineticscroller.h"

#include <QQuickWindow>

KineticScroller::KineticScroller(QQuickItem *parent) : QQuickItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    m_clock.start();
}

void KineticScroller::setTarget(QQuickItem *target) {
    if (target != m_target) {
        m_target = target;
        emit targetChanged();
    }
}

void KineticScroller::itemChange(ItemChange change, const ItemChangeData &value) {
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange && value.window) {
        connect(value.window, &QQuickWindow::afterAnimating, this, &KineticScroller::onFrame);
        // A click or touch on the list catches it while it glides
        value.window->installEventFilter(this);
    }
}

bool KineticScroller::eventFilter(QObject *, QEvent *event) {
    if (m_momentum.running() && m_target
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TouchBegin)) {
        const auto *pointer = static_cast<QSinglePointEvent *>(event);
        if (m_target->contains(m_target->mapFromScene(pointer->scenePosition()))) {
            m_momentum.stop();
        }
    }
    return false;
}

bool KineticScroller::scrollBy(qreal dy) {
    if (!m_target) {
        return false;
    }
    const qreal top = m_target->property("originY").toReal();
    const qreal bottom = top + std::max<qreal>(0, m_target->property("contentHeight").toReal() - m_target->height());
    const qreal wanted = m_target->property("contentY").toReal() - dy;
    m_target->setProperty("contentY", std::clamp(wanted, top, bottom));
    return wanted >= top && wanted <= bottom;
}

void KineticScroller::wheelEvent(QWheelEvent *event) {
    // The list underneath would swallow Ctrl+Wheel, so it is taken here
    if (event->modifiers() & Qt::ControlModifier) {
        event->accept();
        m_zoomPending += event->angleDelta().y();
        if (std::abs(m_zoomPending) >= 120) {
            emit zoomRequested(m_zoomPending > 0 ? 1 : -1);
            m_zoomPending = 0;
        }
        return;
    }
    if (!Momentum::isTouchpad(event)) {
        event->ignore(); // mouse wheels keep the list's own behaviour
        return;
    }
    event->accept();
    const QPointF moved = m_momentum.feed(event);
    if (!moved.isNull()) {
        scrollBy(moved.y());
    }
    if (m_momentum.running() && window()) {
        window()->update();
    }
}

void KineticScroller::onFrame() {
    if (!m_momentum.running()) {
        m_lastFrame = -1;
        return;
    }
    const qint64 now = m_clock.elapsed();
    const qreal dt = m_lastFrame < 0 ? 1.0 / 120 : std::min(0.05, (now - m_lastFrame) / 1000.0);
    m_lastFrame = now;
    if (!scrollBy(m_momentum.step(dt).y())) {
        m_momentum.stop();
    }
    if (window()) {
        window()->update();
    }
}
