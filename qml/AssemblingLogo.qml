import QtQuick
import QtQuick.Effects
import QtQuick.Window
import org.kde.kirigami as Kirigami

// The icon assembling itself: the ground slides up, the legs and stairs grow, the cab and roof drop on, the two
// panes swing out and their suns, mountains and waves rise into them, and light passes over the finished tower.
// Each group of the icon's parts is its own picture (image://logo), all driven by one clock. It plays whenever
// `active` turns true; afterwards, and where animations are switched off, this is simply the icon.
Item {
    id: logo

    property bool active: false
    readonly property real end: 5.2          // seconds
    property real clock: end
    readonly property bool assembling: clock < end
    readonly property real unit: width / 48  // one unit of the icon's canvas
    readonly property size pixels: Qt.size(Math.ceil(width * Screen.devicePixelRatio), Math.ceil(height * Screen.devicePixelRatio))

    function part(ids) { return "image://logo/55/" + ids }

    // [parts, start, duration, effect, a, b]
    readonly property var spec: [
        ["0", 2.10, 0.80, "unfold", 24],
        ["1,2,3,4", 0.00, 0.55, "move", 0, 6],
        ["5,6", 0.22, 0.50, "unfold", 24],
        ["7,8", 0.45, 0.65, "grow", 40, 17.6],
        ["9,10", 1.12, 0.32, "grow", 25, 17.6],
        ["11,12", 0.96, 0.32, "grow", 34.4, 26.8],
        ["13,14", 0.80, 0.32, "grow", 39.8, 34.6],
        ["15,16,17", 1.28, 0.45, "drop", -9],
        ["18,19,20", 1.10, 0.45, "drop", -9],
        ["21,22,23", 1.66, 0.45, "grow", 15, 7],
        ["24,25,26,27", 1.95, 0.35, "grow", 15, 12.9],
        ["28,29,30", 1.74, 0.45, "grow", 15, 7],
        ["31,32,33", 1.45, 0.50, "drop", -12],
        ["34,35,36", 2.00, 0.60, "drop", -16],
        ["37,38,39", 2.32, 0.70, "swing", -26, 0],
        ["40,41", 3.05, 0.95, "rise", 9, "left"],
        ["42,43,44", 2.95, 0.70, "rise", 11, "left"],
        ["45", 3.55, 0.45, "fade"],
        ["46", 2.32, 0.70, "swing", -26, 0],
        ["47,48,49", 2.46, 0.70, "swing", 26, 0],
        ["50", 3.20, 0.95, "rise", 9, "right"],
        ["51", 3.08, 0.70, "rise", 9, "right"],
        ["52", 3.24, 0.70, "rise", 8, "right"],
        ["53", 3.70, 0.45, "fade"],
        ["54", 2.46, 0.70, "swing", 26, 0]
    ]

    function smooth(x) { return x * x * (3 - 2 * x) }
    function easeOut(x) { return 1 - Math.pow(1 - x, 3) }
    function overshoot(x, s) { return 1 + (s + 1) * Math.pow(x - 1, 3) + s * Math.pow(x - 1, 2) }

    // The clock waits for every picture; if one cannot be made, the icon is shown whole
    readonly property bool ready: {
        const layers = loader.item
        if (!layers || layers.leftPane.status !== Image.Ready || layers.rightPane.status !== Image.Ready) return false
        for (let i = 0; i < spec.length; ++i) {
            const layer = layers.repeater.count === spec.length ? layers.repeater.itemAt(i) : null
            if (!layer || layer.status !== Image.Ready) return false
        }
        return true
    }
    function giveUp() { run.stop(); clock = end }

    onActiveChanged: {
        run.stop()
        // With KDE's animations switched off the durations are 1 ms at most
        clock = active && Kirigami.Units.longDuration > 1 ? 0 : end
        if (ready && clock === 0) run.restart()
    }
    onReadyChanged: if (ready && clock === 0) run.restart()

    NumberAnimation {
        id: run
        target: logo; property: "clock"
        from: 0; to: logo.end; duration: logo.end * 1000
    }

    Image {
        id: whole
        anchors.fill: parent
        source: "qrc:/icons/io.github.megaguy32.panopticon.svg"
        sourceSize: logo.pixels
        visible: !logo.assembling
    }

    // The pictures exist only while the icon is assembling
    Loader {
        id: loader
        anchors.fill: parent
        active: logo.assembling && logo.width > 0
        sourceComponent: Item {
            property alias repeater: parts
            property alias leftPane: leftMask
            property alias rightPane: rightMask

            // What rises into a pane is seen only through its sky
            Image { id: leftMask; anchors.fill: parent; source: logo.part("39"); sourceSize: logo.pixels; visible: false; onStatusChanged: if (status === Image.Error) logo.giveUp() }
            Image { id: rightMask; anchors.fill: parent; source: logo.part("49"); sourceSize: logo.pixels; visible: false; onStatusChanged: if (status === Image.Error) logo.giveUp() }

            Repeater {
                id: parts
                model: logo.spec
                delegate: Item {
                    id: piece
                    required property var modelData
                    readonly property string effect: modelData[3]
                    readonly property real x01: Math.max(0, Math.min(1, (logo.clock - modelData[1]) / modelData[2]))
                    readonly property int status: picture.status
                    readonly property real swung: logo.overshoot(x01, 1.1)
                    readonly property real shiftX: effect === "move" ? modelData[4] * (1 - logo.easeOut(x01))
                                                 : effect === "swing" ? modelData[4] * (1 - swung) : 0
                    readonly property real shiftY: effect === "move" ? modelData[5] * (1 - logo.easeOut(x01))
                                                 : effect === "swing" ? modelData[5] * (1 - swung)
                                                 : effect === "drop" ? modelData[4] * (1 - logo.overshoot(x01, 1.5))
                                                 : effect === "rise" ? modelData[4] * (1 - logo.easeOut(x01)) : 0
                    // Growing parts are uncovered from the bottom up, between two heights of the canvas
                    readonly property real covered: effect === "grow" && x01 < 1
                        ? (modelData[4] + (modelData[5] - modelData[4]) * logo.smooth(x01)) * logo.unit : 0

                    width: logo.width
                    height: logo.height
                    visible: x01 > 0
                    opacity: effect === "move" ? Math.min(1, x01 * 1.6) : effect === "unfold" ? Math.min(1, x01 * 1.8)
                           : effect === "drop" ? Math.min(1, x01 * 3) : effect === "swing" ? Math.min(1, x01 * 2)
                           : effect === "fade" ? logo.smooth(x01) : 1

                    // The mask is on an item of its own: an effect on the delegate itself would be restacked by the
                    // Repeater, and the parts would be drawn in the wrong order
                    Item {
                        anchors.fill: parent
                        layer.enabled: piece.effect === "rise"
                        layer.effect: MultiEffect {
                            autoPaddingEnabled: false
                            maskEnabled: true
                            maskSource: piece.modelData[5] === "left" ? leftMask : rightMask
                            maskThresholdMin: 0.5
                            maskSpreadAtMin: 1.0
                        }

                        Item {
                            y: piece.covered
                            width: parent.width
                            height: parent.height - piece.covered
                            clip: piece.covered > 0

                            Image {
                                id: picture
                                x: piece.shiftX * logo.unit
                                y: piece.shiftY * logo.unit - piece.covered
                                width: logo.width
                                height: logo.height
                                source: logo.part(piece.modelData[0])
                                sourceSize: logo.pixels
                                onStatusChanged: if (status === Image.Error) logo.giveUp()
                                transform: Scale {
                                    origin.x: piece.effect === "unfold" ? piece.modelData[4] * logo.unit : 0
                                    xScale: piece.effect === "unfold" ? Math.max(0.02, logo.overshoot(piece.x01, 0.9)) : 1
                                }
                            }
                        }
                    }
                }
            }

            // One pass of light across the finished tower
            Item {
                id: shine
                readonly property real pass: (logo.clock - 4.15) / 0.85
                anchors.fill: parent
                visible: pass > 0 && pass < 1
                layer.enabled: visible
                layer.effect: MultiEffect {
                    autoPaddingEnabled: false
                    maskEnabled: true
                    maskSource: whole
                    maskThresholdMin: 0.5
                    maskSpreadAtMin: 1.0
                }
                Rectangle {
                    readonly property real centre: (-70 + logo.smooth(Math.max(0, Math.min(1, shine.pass))) * 365 - 53.5) / 3.75
                    width: 12 * logo.unit
                    height: 80 * logo.unit
                    x: centre * logo.unit - width / 2
                    y: 24 * logo.unit - height / 2
                    rotation: 15.4
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: "#00ffffff" }
                        GradientStop { position: 0.3; color: "#70ffffff" }
                        GradientStop { position: 0.5; color: "#96ffffff" }
                        GradientStop { position: 0.7; color: "#70ffffff" }
                        GradientStop { position: 1.0; color: "#00ffffff" }
                    }
                }
            }
        }
    }
}
