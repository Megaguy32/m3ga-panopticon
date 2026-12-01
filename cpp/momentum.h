#pragma once

// Touchpad scrolling with momentum, as in Firefox or on Android: the content
// follows the fingers, then keeps going after they lift and slows down
// exponentially. Owners feed it wheel events and step it once per frame.

#include <QElapsedTimer>
#include <QPointF>
#include <QVector>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

class Momentum {
public:
    Momentum() { m_clock.start(); }

    // Whether the event comes from a touchpad (phases, or pixel deltas)
    static bool isTouchpad(const QWheelEvent *event) {
        return event->phase() != Qt::NoScrollPhase || !event->pixelDelta().isNull();
    }

    // Feeds a touchpad event. Returns how far the content should move now, in
    // the direction the fingers moved; when they lift, the glide starts.
    QPointF feed(const QWheelEvent *event) {
        const qint64 now = m_clock.elapsed();
        const Qt::ScrollPhase phase = event->phase();
        if (phase == Qt::ScrollBegin) {
            stop();
        }
        if (phase == Qt::ScrollEnd || phase == Qt::ScrollMomentum) {
            release(now);
            return {};
        }
        const QPointF pixels = event->pixelDelta();
        if (pixels.isNull()) {
            return {};
        }
        m_running = false;
        // Without phases the lift cannot be detected, so there is no glide
        if (phase != Qt::NoScrollPhase) {
            m_samples.erase(std::remove_if(m_samples.begin(), m_samples.end(),
                                           [now](const auto &s) { return now - s.first >= 100; }),
                            m_samples.end());
            m_samples.append({now, pixels});
        }
        return pixels;
    }

    // Advances the glide by dt seconds; returns the distance to move
    QPointF step(qreal dt) {
        if (!m_running) {
            return {};
        }
        const QPointF moved = m_velocity * dt;
        m_velocity *= std::exp(-dt / kTimeConstant);
        if (std::hypot(m_velocity.x(), m_velocity.y()) < 30) {
            m_running = false;
        }
        return moved;
    }

    bool running() const { return m_running; }

    void stop() {
        m_running = false;
        m_samples.clear();
    }

private:
    static constexpr qreal kTimeConstant = 0.325; // seconds; larger glides further

    void release(qint64 now) {
        QPointF sum;
        int count = 0;
        qint64 first = now;
        for (const auto &sample : std::as_const(m_samples)) {
            if (now - sample.first < 100) {
                sum += sample.second;
                first = std::min(first, sample.first);
                ++count;
            }
        }
        m_samples.clear();
        // Fingers that rested before lifting leave no momentum
        if (count < 2) {
            return;
        }
        m_velocity = sum / std::max(0.016, (now - first) / 1000.0);
        m_running = std::hypot(m_velocity.x(), m_velocity.y()) > 150;
    }

    QElapsedTimer m_clock;
    QVector<std::pair<qint64, QPointF>> m_samples;
    QPointF m_velocity;
    bool m_running = false;
};
