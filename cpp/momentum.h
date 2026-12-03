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
        // Time is the input device's own: events that wait behind a stalled interface
        // keep the moment their fingers made them, so speeds stay in px per real second
        const qint64 now = event->timestamp() != 0 ? qint64(event->timestamp()) : m_clock.elapsed();
        const Qt::ScrollPhase phase = event->phase();
        if (phase == Qt::ScrollBegin) {
            // Fingers down: the glide pauses under them. Should this turn out to be a flick,
            // it joins the glide that was running; a touch that rests just stops it.
            // (The begin can arrive more than once; only the first one counts)
            if (!(m_touching && now - m_beganAt < 400)) {
                const bool gliding = m_running;
                const QPointF was = m_velocity;
                stop();
                m_touching = true;
                m_beganAt = now;
                if (gliding) {
                    m_carry = was;
                    m_carryAt = now;
                }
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
    // The fastest glide allowed: about how fast the view's whole content can pass in a few seconds
    void setTopSpeed(qreal pixelsPerSecond) { m_topSpeed = std::clamp(pixelsPerSecond, 8000.0, 2.0e6); }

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
        m_touching = false;
    }

private:
    static constexpr qreal kTimeConstant = 0.325; // seconds; larger glides further
    // Flicks compound. A flick in the direction of the glide, within a moment of the last one,
    // raises a boost that multiplies the flick's own speed; the step is sized so that about
    // kFlicksToTop of them reach the top speed (a few screens a second for a small view, the
    // whole of a huge one in a few seconds). A flick against the glide takes one step of the
    // boost back off, more for a stronger flick; once the glide is slower than the flick,
    // the flick takes over and the view turns. A touch that rests, or a slow drag, just stops.
    static constexpr int kFlicksToTop = 10;
    static constexpr qreal kReferenceFlick = 2000; // px/s: a typical flick
    static constexpr qint64 kRunMs = 1500;         // flicks closer together than this belong to one run
    static constexpr qint64 kFlickWithinMs = 700;  // a touch longer than this was a drag

    void release(qint64 now) {
        m_touching = false;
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
        const qreal own = std::hypot(velocity.x(), velocity.y());
        const bool gliding = !m_carry.isNull() && now - m_carryAt < kFlickWithinMs;
        const bool inRun = gliding && m_runAt > 0 && now - m_runAt < kRunMs;
        // One step of the boost: the same ratio each time, sized to climb from an ordinary flick to the top
        const qreal step = std::clamp(std::pow(m_topSpeed / std::max(own, kReferenceFlick), 1.0 / (kFlicksToTop - 1)),
                                      1.25, 2.4);
        if (gliding && QPointF::dotProduct(m_carry, velocity) > 0) {
            // With the glide: the boost climbs (a flick that is not part of a run starts one)
            m_boost = (inRun ? m_boost : 1.0) * step;
            velocity *= m_boost;
        } else if (gliding) {
            // Against the glide: it falls back steps (one for an ordinary flick, up to three for a
            // hard one); once it is slower than the flick itself, the flick takes over
            const qreal speed = std::hypot(m_carry.x(), m_carry.y());
            const qreal back = std::pow(step, std::clamp(own / kReferenceFlick, 0.5, 3.0));
            if (speed / back > own) {
                velocity = m_carry / back;
                m_boost = std::max(1.0, m_boost / back);
            } else {
                m_boost = 1.0;
            }
        } else {
            m_boost = 1.0;
        }
        m_runAt = now;
        m_carry = {};
        const qreal fastest = std::hypot(velocity.x(), velocity.y());
        if (fastest > m_topSpeed) {
            velocity *= m_topSpeed / fastest;
        }
        m_velocity = velocity;
        m_running = std::hypot(m_velocity.x(), m_velocity.y()) > 150;
    }

    QElapsedTimer m_clock;
    QVector<std::pair<qint64, QPointF>> m_samples;
    QPointF m_velocity;
    qreal m_topSpeed = 60000;
    qreal m_boost = 1;   // how much the current run of flicks has multiplied the flick's own speed
    qint64 m_runAt = 0;  // when the last flick lifted
    QPointF m_carry;     // the glide that was running when the fingers came down
    qint64 m_carryAt = 0;
    bool m_running = false;
    bool m_touching = false; // fingers are down
    qint64 m_beganAt = 0;
};
