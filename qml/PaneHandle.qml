import QtQuick
import org.kde.kirigami as Kirigami

// A splitter handle: a grab area wider than the line it moves, the matching
// resize cursor, and an accent line while hovered or dragged.
MouseArea {
    id: handle

    required property var resizer
    required property string divider
    readonly property bool upright: divider === "tree" || divider === "map"
    readonly property int grip: Kirigami.Units.smallSpacing * 2

    z: 50
    hoverEnabled: true
    preventStealing: true
    cursorShape: upright ? Qt.SplitHCursor : Qt.SplitVCursor
    onPressed: function(mouse) { resizer.grab(divider, mapToItem(null, mouse.x, mouse.y)) }
    onPositionChanged: function(mouse) {
        if (pressed)
            resizer.dragTo(mapToItem(null, mouse.x, mouse.y))
    }
    onReleased: resizer.release()
    onCanceled: resizer.release()

    Rectangle {
        anchors.centerIn: parent
        width: handle.upright ? 2 : parent.width
        height: handle.upright ? parent.height : 2
        color: Kirigami.Theme.highlightColor
        visible: handle.containsMouse || handle.pressed
    }
}
