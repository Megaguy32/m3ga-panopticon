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
            // Fingers down: the glide pauses under them. Should this turn out to be a flick,
            // it joins the glide that was running; a touch that rests just stops it.
            const bool gliding = m_running;
            const QPointF was = m_velocity;
            stop();
            if (gliding) {
                m_carry = was;
                m_carryAt = now;
            }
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
        m_carry = {};
    }

private:
    static constexpr qreal kTimeConstant = 0.325; // seconds; larger glides further
    // A flick in the direction of the glide adds to it, and the speed already gained is kept
    // with a little extra, so flick after flick it builds up. A flick against the glide takes
    // its own strength off it: an equal one stops it, a weaker one slows it in proportion.
    static constexpr qreal kCompound = 1.2;
    static constexpr qreal kMaxSpeed = 60000; // px/s
    static constexpr qint64 kFlickWithinMs = 700; // a touch longer than this was a drag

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
        QPointF velocity = sum / std::max(0.016, (now - first) / 1000.0);
        if (!m_carry.isNull() && now - m_carryAt < kFlickWithinMs) {
            const bool along = QPointF::dotProduct(m_carry, velocity) > 0;
            velocity += along ? m_carry * kCompound : m_carry;
        }
        m_carry = {};
        const qreal speed = std::hypot(velocity.x(), velocity.y());
        if (speed > kMaxSpeed) {
            velocity *= kMaxSpeed / speed;
        }
        m_velocity = velocity;
        m_running = std::hypot(m_velocity.x(), m_velocity.y()) > 150;
    }

    QElapsedTimer m_clock;
    QVector<std::pair<qint64, QPointF>> m_samples;
    QPointF m_velocity;
    QPointF m_carry;     // the glide that was running when the fingers came down
    qint64 m_carryAt = 0;
    bool m_running = false;
};
