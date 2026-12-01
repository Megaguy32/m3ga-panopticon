import QtQuick

// Gives a vertical list touchpad momentum. Place it over the list.
MouseArea {
    id: area
    required property Flickable target

    anchors.fill: parent
    acceptedButtons: Qt.NoButton

    // Ctrl+Wheel: one step per wheel notch
    signal zoomRequested(int steps)
    property real zoomPending: 0

    onWheel: function(event) {
        // The list underneath would swallow Ctrl+Wheel, so it is taken here
        if (event.modifiers & Qt.ControlModifier) {
            zoomPending += event.angleDelta.y
            if (Math.abs(zoomPending) >= 120) {
                zoomRequested(zoomPending > 0 ? 1 : -1)
                zoomPending = 0
            }
        } else if (!momentum.feed(event)) {
            event.accepted = false // mouse wheels keep the list's own behaviour
        }
    }

    Fling {
        id: momentum
        onMoved: function(dx, dy) {
            const list = area.target
            const top = list.originY
            const bottom = top + Math.max(0, list.contentHeight - list.height)
            const wanted = list.contentY - dy
            list.contentY = Math.max(top, Math.min(bottom, wanted))
            if (wanted < top || wanted > bottom)
                stop()
        }
    }

    // A touch or click catches the moving list. The handler belongs to the list:
    // on this overlay it would take the clicks away from the rows underneath.
    PointHandler {
        parent: area.target
        acceptedButtons: Qt.AllButtons
        onActiveChanged: if (active) momentum.stop()
    }
}
