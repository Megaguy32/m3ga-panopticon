import QtQuick

// Momentum for touchpad scrolling: follows the fingers, then keeps going after
// they lift and slows down exponentially, as in Firefox or on Android.
Item {
    id: fling
    visible: false

    // Distance to scroll by, in pixels, in the direction the fingers moved
    signal moved(real dx, real dy)

    readonly property bool running: momentum.running
    readonly property real timeConstant: 0.325 // seconds; larger glides further
    property real velocityX: 0
    property real velocityY: 0
    property var samples: []

    function stop() {
        momentum.running = false
        samples = []
    }

    // Returns false for events that are not touchpad scrolling (mouse wheels).
    function feed(event) {
        const dx = event.pixelDelta.x
        const dy = event.pixelDelta.y
        if (event.phase === Qt.ScrollEnd) {
            release()
            return true
        }
        if (event.phase === Qt.ScrollBegin) {
            stop()
        }
        if (dx === 0 && dy === 0)
            return event.phase !== Qt.NoScrollPhase
        momentum.running = false
        moved(dx, dy)
        // Without phases the lift cannot be detected, so there is no momentum
        if (event.phase !== Qt.NoScrollPhase) {
            const now = Date.now()
            samples = samples.filter(s => now - s.time < 100).concat([{ time: now, x: dx, y: dy }])
        }
        return true
    }

    function release() {
        const now = Date.now()
        const recent = samples.filter(s => now - s.time < 100)
        samples = []
        // Fingers that rested before lifting leave no momentum
        if (recent.length < 2)
            return
        const span = Math.max(0.016, (now - recent[0].time) / 1000)
        let x = 0, y = 0
        for (const s of recent) {
            x += s.x
            y += s.y
        }
        velocityX = x / span
        velocityY = y / span
        if (Math.hypot(velocityX, velocityY) > 150)
            momentum.running = true
    }

    FrameAnimation {
        id: momentum
        onTriggered: {
            const dt = Math.min(0.05, frameTime)
            const decay = Math.exp(-dt / fling.timeConstant)
            fling.moved(fling.velocityX * dt, fling.velocityY * dt)
            fling.velocityX *= decay
            fling.velocityY *= decay
            if (Math.hypot(fling.velocityX, fling.velocityY) < 30)
                running = false
        }
    }
}
