import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Modal pane resizing. Arrows grow (Right, Up) and shrink (Left, Down) the
// highlighted pane while the others share the difference in proportion. Tab and
// Shift+Tab walk the panes in order, Alt+Arrows move between them on screen,
// Escape returns to normal mode.
Item {
    id: resizer

    property bool active: false
    // Whether a point of the window is on a file or folder of the view
    property var itemUnder: function(point) { return false }
    property string current: "main"

    // Provided by the window
    property var panes: ({})          // name -> item
    property bool treeShown: false
    property bool mapShown: true
    property real rowWidth: 0         // width shared by folders, main view and minimap
    property real columnHeight: 0     // height shared by location bar, views and status bar
    property real naturalTop: 0
    property real naturalBottom: 0
    // The pane that has the keyboard, supplied by the window
    property var focusedPane: () => "main"

    // Sizes the user chose; 0 means the natural height of that bar
    property real treeWidth: Kirigami.Units.gridUnit * 14
    property real mapWidth: 58
    property real topSize: 0
    property real bottomSize: 0

    // The bars never get lower than their contents
    readonly property real topHeight: Math.max(naturalTop, topSize)
    readonly property real bottomHeight: Math.max(naturalBottom, bottomSize)
    readonly property real step: Kirigami.Units.gridUnit

    readonly property var titles: ({ location: "Location bar", tree: "Folders", main: "Main view",
                                     map: "Minimap", status: "Status bar" })
    readonly property var order: ["location", "tree", "main", "map", "status"].filter(
        name => (name !== "tree" || treeShown) && (name !== "map" || mapShown))
    readonly property var middle: order.filter(name => name !== "location" && name !== "status")
    property string lastMiddle: "main"

    Component.onCompleted: {
        treeWidth = AppController.viewSetting("treeWidth", treeWidth)
        mapWidth = AppController.viewSetting("mapWidth", mapWidth)
        topSize = AppController.viewSetting("topHeight", 0)
        bottomSize = AppController.viewSetting("bottomHeight", 0)
    }

    function save() {
        AppController.saveViewSetting("treeWidth", treeWidth)
        AppController.saveViewSetting("mapWidth", mapWidth)
        AppController.saveViewSetting("topHeight", topSize)
        AppController.saveViewSetting("bottomHeight", bottomSize)
    }

    function setActive(on) {
        if (active === on)
            return
        if (on) {
            const focused = focusedPane()
            current = order.indexOf(focused) >= 0 ? focused : "main"
        } else {
            release()
            save()
        }
        active = on
    }

    // ── Mouse: a divider follows the pointer exactly ───────────────────────

    property var held: null
    readonly property int reach: Kirigami.Units.smallSpacing + 2

    function grab(divider, point) {
        const size = { tree: treeWidth, map: mapWidth, top: topHeight, bottom: bottomHeight }[divider]
        held = { divider: divider, x: point.x, y: point.y, size: size }
    }

    function dragTo(point) {
        if (!held)
            return
        const clamp = (v, low, high) => Math.round(Math.max(low, Math.min(high, v)))
        const dx = point.x - held.x
        const dy = point.y - held.y
        if (held.divider === "tree")
            treeWidth = clamp(held.size + dx, Kirigami.Units.gridUnit * 6,
                              rowWidth - (mapShown ? mapWidth : 0) - 200)
        else if (held.divider === "map")
            mapWidth = clamp(held.size - dx, 24, rowWidth - (treeShown ? treeWidth : 0) - 200)
        else if (held.divider === "top")
            topSize = clamp(held.size + dy, naturalTop, columnHeight - bottomHeight - 150)
        else
            bottomSize = clamp(held.size - dy, naturalBottom, columnHeight - topHeight - 150)
    }

    function release() {
        if (held) {
            held = null
            save()
        }
    }

    // Whether a window position lies on a pane
    function inside(name, point) {
        const item = panes[name]
        if (!item || order.indexOf(name) < 0)
            return false
        const local = item.mapFromItem(null, point.x, point.y)
        return local.x >= 0 && local.y >= 0 && local.x < item.width && local.y < item.height
    }

    // The divider within reach of a point, if any
    function dividerAt(point) {
        if (!panes.location || !panes.status)
            return ""
        const top = panes.location.mapToItem(null, 0, panes.location.height).y
        const bottom = panes.status.mapToItem(null, 0, 0).y
        if (Math.abs(point.y - top) <= reach)
            return "top"
        if (Math.abs(point.y - bottom) <= reach)
            return "bottom"
        if (point.y > top && point.y < bottom) {
            if (treeShown && Math.abs(point.x - panes.tree.mapToItem(null, panes.tree.width, 0).x) <= reach)
                return "tree"
            if (mapShown && Math.abs(point.x - panes.map.mapToItem(null, 0, 0).x) <= reach)
                return "map"
        }
        return ""
    }

    // While the mode is on, the mouse only resizes: drag any border, or click a
    // pane to choose it
    MouseArea {
        id: grabber
        parent: QQC2.Overlay.overlay
        anchors.fill: parent
        z: 950
        visible: resizer.active
        hoverEnabled: true
        property string over: ""
        readonly property string divider: resizer.held ? resizer.held.divider : over
        cursorShape: divider === "tree" || divider === "map" ? Qt.SplitHCursor
                     : divider !== "" ? Qt.SplitVCursor : Qt.ArrowCursor

        onPositionChanged: function(mouse) {
            const point = mapToItem(null, mouse.x, mouse.y)
            if (pressed && resizer.held)
                resizer.dragTo(point)
            else
                over = resizer.dividerAt(point)
        }
        onPressed: function(mouse) {
            const point = mapToItem(null, mouse.x, mouse.y)
            const divider = resizer.dividerAt(point)
            if (divider !== "") {
                resizer.current = { tree: "tree", map: "map", top: "location", bottom: "status" }[divider]
                resizer.grab(divider, point)
            } else {
                // The minimap lies within the main view, so it is tried first
                const name = ["map", "tree", "location", "status", "main"].find(n => resizer.inside(n, point))
                // A file or folder in the view is never only a pane: the click ends
                // the mode and goes on to it
                if (name === "main" && resizer.itemUnder(point)) {
                    resizer.setActive(false)
                    mouse.accepted = false
                    return
                }
                if (name)
                    resizer.current = name
            }
        }
        onReleased: resizer.release()
        onCanceled: resizer.release()
        onWheel: function(wheel) { wheel.accepted = true }
    }

    // Gives `name` a new size; the others in `sizes` share what is left in the
    // proportion they had, none going below its minimum.
    function redistribute(sizes, minimums, name, delta) {
        const names = Object.keys(sizes)
        const total = names.reduce((sum, n) => sum + sizes[n], 0)
        const others = names.filter(n => n !== name)
        if (others.length === 0)
            return sizes
        const most = total - others.reduce((sum, n) => sum + minimums[n], 0)
        const wanted = Math.max(minimums[name], Math.min(most, sizes[name] + delta))
        let result = {}
        result[name] = wanted
        let room = total - wanted
        let flexible = others.slice()
        // Panes that would fall below their minimum are pinned to it first
        for (let i = 0; i < flexible.length; ) {
            const share = flexible.reduce((sum, n) => sum + sizes[n], 0)
            const n = flexible[i]
            if (sizes[n] * room / share < minimums[n]) {
                result[n] = minimums[n]
                room -= minimums[n]
                flexible.splice(i, 1)
                i = 0
            } else {
                i++
            }
        }
        const share = flexible.reduce((sum, n) => sum + sizes[n], 0)
        for (const n of flexible)
            result[n] = sizes[n] * room / share
        return result
    }

    function resizeWidth(delta) {
        if (middle.indexOf(current) < 0)
            return // the bars span the window
        let sizes = {}
        let minimums = {}
        if (treeShown) {
            sizes.tree = treeWidth
            minimums.tree = Kirigami.Units.gridUnit * 6
        }
        if (mapShown) {
            sizes.map = mapWidth
            minimums.map = 24
        }
        sizes.main = Math.max(200, rowWidth - (sizes.tree ?? 0) - (sizes.map ?? 0))
        minimums.main = 200
        const result = redistribute(sizes, minimums, current, delta)
        if (treeShown)
            treeWidth = result.tree
        if (mapShown)
            mapWidth = result.map
    }

    function resizeHeight(delta) {
        const name = middle.indexOf(current) >= 0 ? "middle" : current
        const result = redistribute(
            { location: topHeight, middle: columnHeight - topHeight - bottomHeight, status: bottomHeight },
            { location: naturalTop, middle: 150, status: naturalBottom },
            name, delta)
        topSize = result.location
        bottomSize = result.status
    }

    function move(direction) {
        if (current !== "location" && current !== "status")
            lastMiddle = current
        const inMiddle = middle.indexOf(current)
        if (direction === Qt.Key_Left && inMiddle > 0)
            current = middle[inMiddle - 1]
        else if (direction === Qt.Key_Right && inMiddle >= 0 && inMiddle < middle.length - 1)
            current = middle[inMiddle + 1]
        else if (direction === Qt.Key_Up)
            current = current === "status" ? (middle.indexOf(lastMiddle) >= 0 ? lastMiddle : "main")
                                           : "location"
        else if (direction === Qt.Key_Down)
            current = current === "location" ? (middle.indexOf(lastMiddle) >= 0 ? lastMiddle : "main")
                                             : "status"
    }

    // Every key while the mode is active ends up here
    function key(code, modifiers) {
        const arrow = code === Qt.Key_Left || code === Qt.Key_Right
                      || code === Qt.Key_Up || code === Qt.Key_Down
        if (code === Qt.Key_Escape) {
            setActive(false)
        } else if (code === Qt.Key_Tab || code === Qt.Key_Backtab) {
            const back = code === Qt.Key_Backtab || (modifiers & Qt.ShiftModifier)
            const i = order.indexOf(current)
            current = order[(i + (back ? order.length - 1 : 1)) % order.length]
        } else if (arrow && (modifiers & Qt.AltModifier)) {
            move(code)
        } else if (code === Qt.Key_Right) {
            resizeWidth(step)
        } else if (code === Qt.Key_Left) {
            resizeWidth(-step)
        } else if (code === Qt.Key_Up) {
            resizeHeight(step)
        } else if (code === Qt.Key_Down) {
            resizeHeight(-step)
        }
    }

    // The translucent outline KWin uses to mark a window. It is a child of the
    // pane it marks, so its edges are the pane's edges in every frame.
    Rectangle {
        parent: resizer.panes[resizer.current] || resizer
        anchors.fill: parent
        // The minimap sits inside the main view's item
        anchors.rightMargin: resizer.current === "main" && resizer.mapShown && resizer.panes.map
                             ? resizer.panes.map.width : 0
        z: 900
        visible: resizer.active
        radius: Kirigami.Units.cornerRadius
        color: Qt.alpha(Kirigami.Theme.highlightColor, 0.22)
        border.width: 3
        border.color: Kirigami.Theme.highlightColor

        Rectangle {
            anchors.centerIn: parent
            width: label.implicitWidth + Kirigami.Units.largeSpacing * 2
            height: label.implicitHeight + Kirigami.Units.smallSpacing * 2
            visible: parent.height >= height && parent.width >= width
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.backgroundColor
            border.width: 1
            border.color: Kirigami.Theme.highlightColor

            QQC2.Label {
                id: label
                anchors.centerIn: parent
                text: {
                    const item = resizer.panes[resizer.current]
                    const size = item ? "  " + Math.round(item.width) + " × " + Math.round(item.height) : ""
                    return (resizer.titles[resizer.current] ?? "") + size
                }
            }
        }
    }
}
