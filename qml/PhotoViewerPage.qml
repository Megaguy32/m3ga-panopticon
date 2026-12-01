import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: viewerRoot

    objectName: "photoViewerPage"
    readonly property bool navView: true
    clip: true

    // "Label (shortcut)", following whatever is configured in the shortcuts dialog
    function sc(label, name) {
        const keys = AppController.shortcutRevision >= 0 ? AppController.shortcutLabel(name) : ""
        return keys.length > 0 ? label + " (" + keys + ")" : label
    }

    readonly property bool contextMenuOpen: viewerContextMenu.visible

    property string hoveredPixelInfo: ""
    property string hoveredHexSwatch: ""

    readonly property int nativeWidth: photoImage.implicitWidth > 0
                                       ? photoImage.implicitWidth
                                       : Math.max(1, AppController.currentImageWidth)
    readonly property int nativeHeight: photoImage.implicitHeight > 0
                                        ? photoImage.implicitHeight
                                        : Math.max(1, AppController.currentImageHeight)

    readonly property real fitScale: {
        let vw = Math.max(1, viewerRoot.width)
        let vh = Math.max(1, viewerRoot.height)
        return Math.min(vw / nativeWidth, vh / nativeHeight)
    }

    readonly property real effectiveScale: AppController.zoomMode === "explicit"
                                           ? AppController.zoomFactor
                                           : fitScale

    readonly property int effectivePercent: Math.max(1, Math.round(effectiveScale * 100))

    readonly property real scaledWidth: nativeWidth * effectiveScale
    readonly property real scaledHeight: nativeHeight * effectiveScale

    readonly property int imageScreenX: {
        if (scaledWidth <= viewerRoot.width) {
            return Math.round((viewerRoot.width - scaledWidth) * 0.5)
        }
        let rawX = viewerRoot.width * 0.5 - AppController.panNormX * scaledWidth
        return Math.round(Math.max(viewerRoot.width - scaledWidth, Math.min(0, rawX)))
    }

    readonly property int imageScreenY: {
        if (scaledHeight <= viewerRoot.height) {
            return Math.round((viewerRoot.height - scaledHeight) * 0.5)
        }
        let rawY = viewerRoot.height * 0.5 - AppController.panNormY * scaledHeight
        return Math.round(Math.max(viewerRoot.height - scaledHeight, Math.min(0, rawY)))
    }

    Connections {
        target: AppController
        function onViewerZoomStepRequested(multiplier) {
            viewerRoot.zoomStep(multiplier > 1 ? 1 : -1, viewerRoot.width * 0.5, viewerRoot.height * 0.5)
        }
        function onViewerPanRequested(dxScreen, dyScreen) {
            viewerRoot.panByPixels(dxScreen, dyScreen)
        }
    }

    function clampNormForAxis(normVal, viewportLen, scaledLen) {
        if (scaledLen <= viewportLen)
            return 0.5
        let minNorm = Math.min(0.5, (viewportLen * 0.5) / scaledLen)
        let maxNorm = Math.max(0.5, 1.0 - (viewportLen * 0.5) / scaledLen)
        return Math.max(minNorm, Math.min(maxNorm, normVal))
    }

    function panByPixels(dxScreen, dyScreen) {
        let newImgX = imageScreenX + dxScreen
        let newImgY = imageScreenY + dyScreen
        let nx = scaledWidth > viewerRoot.width
                 ? clampNormForAxis((viewerRoot.width * 0.5 - newImgX) / scaledWidth, viewerRoot.width, scaledWidth)
                 : 0.5
        let ny = scaledHeight > viewerRoot.height
                 ? clampNormForAxis((viewerRoot.height * 0.5 - newImgY) / scaledHeight, viewerRoot.height, scaledHeight)
                 : 0.5
        AppController.setPanNorm(nx, ny)
    }

    function zoomAroundPoint(multiplier, anchorX, anchorY) {
        let oldScale = Math.max(0.01, effectiveScale)
        let oldScaledW = nativeWidth * oldScale
        let oldScaledH = nativeHeight * oldScale

        let u = oldScaledW > 0 ? Math.max(0.0, Math.min(1.0, (anchorX - imageScreenX) / oldScaledW)) : 0.5
        let v = oldScaledH > 0 ? Math.max(0.0, Math.min(1.0, (anchorY - imageScreenY) / oldScaledH)) : 0.5

        AppController.stepZoom(oldScale, multiplier)

        let newScale = AppController.zoomFactor
        let newScaledW = nativeWidth * newScale
        let newScaledH = nativeHeight * newScale

        let desiredImgX = anchorX - u * newScaledW
        let desiredImgY = anchorY - v * newScaledH

        let nx = clampNormForAxis((viewerRoot.width * 0.5 - desiredImgX) / newScaledW, viewerRoot.width, newScaledW)
        let ny = clampNormForAxis((viewerRoot.height * 0.5 - desiredImgY) / newScaledH, viewerRoot.height, newScaledH)
        AppController.setPanNorm(nx, ny)
    }

    // ── Touchpad / Touchscreen Gestures ──────────────────────────────────────
    // Zooms to an exact scale, keeping the point under (anchorX, anchorY) still.
    function zoomTo(scale, anchorX, anchorY) {
        const oldW = nativeWidth * effectiveScale
        const oldH = nativeHeight * effectiveScale
        const u = oldW > 0 ? Math.max(0, Math.min(1, (anchorX - imageScreenX) / oldW)) : 0.5
        const v = oldH > 0 ? Math.max(0, Math.min(1, (anchorY - imageScreenY) / oldH)) : 0.5
        AppController.setZoomRaw(scale)
        const w = nativeWidth * scale
        const h = nativeHeight * scale
        AppController.setPanNorm(
            clampNormForAxis((width * 0.5 - (anchorX - u * w)) / w, width, w),
            clampNormForAxis((height * 0.5 - (anchorY - v * h)) / h, height, h))
    }

    readonly property var zoomSteps: [0.25, 0.33, 0.5, 0.67, 1, 1.5, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 128]

    // Eases from the current scale to a target, keeping the anchor point still.
    function easeTo(scale, anchor, toFit) {
        settle.stop()
        settle.anchor = anchor
        settle.toFit = toFit
        settle.from = effectiveScale
        settle.to = scale
        settle.start()
    }

    // The neighbouring step above or below; "fit" counts as a step of its own.
    function zoomStep(direction, x, y) {
        const from = settle.running ? settle.to : effectiveScale
        const steps = zoomSteps.concat([fitScale]).sort((a, b) => a - b)
        const next = direction > 0 ? steps.find(s => s > from * 1.01)
                                   : steps.reverse().find(s => s < from * 0.99)
        if (next !== undefined)
            easeTo(next, Qt.point(x, y), next === fitScale)
    }

    // After continuous zooming: ease to the nearest step.
    function settleNearest(startScale, anchor) {
        const scale = effectiveScale
        const fit = fitScale
        // Fit is a step of its own, and the floor when zooming out from above it.
        // (Small images may sit below it: pixel art enlarged less than the window.)
        let nearest = fit
        if (!(startScale >= fit * 0.99 && scale <= fit * 1.1)) {
            for (const step of zoomSteps) {
                // Nearest as a ratio, which is how zoom levels are perceived
                if (Math.abs(Math.log(step / scale)) < Math.abs(Math.log(nearest / scale)))
                    nearest = step
            }
        }
        easeTo(nearest, anchor, nearest === fit)
    }

    // Pinching zooms continuously, like Gwenview; letting go eases to the nearest step.
    PinchHandler {
        target: null
        property real startScale: 1.0
        property point center: Qt.point(0, 0)

        onActiveChanged: {
            if (active) {
                settle.stop()
                momentum.stop()
                startScale = viewerRoot.effectiveScale
            } else {
                viewerRoot.settleNearest(startScale, center)
            }
        }
        onActiveScaleChanged: {
            if (!active)
                return
            center = centroid.position
            const floor = Math.min(0.25, viewerRoot.fitScale * 0.5)
            const scale = Math.max(floor, Math.min(128, startScale * activeScale))
            viewerRoot.zoomTo(scale, center.x, center.y)
        }
    }

    property real settleScale: 1
    onSettleScaleChanged: if (settle.running) zoomTo(settleScale, settle.anchor.x, settle.anchor.y)

    NumberAnimation {
        id: settle
        property point anchor: Qt.point(0, 0)
        property bool toFit: false
        target: viewerRoot
        property: "settleScale"
        duration: Kirigami.Units.longDuration
        easing.type: Easing.OutCubic
        onFinished: {
            if (toFit)
                AppController.resetZoomToFit()
            else
                AppController.setExplicitZoom(to)
        }
    }

    Timer {
        id: wheelSettle
        property real startScale: 1
        property point anchor: Qt.point(0, 0)
        interval: 160
        onTriggered: viewerRoot.settleNearest(startScale, anchor)
    }

    function openContextMenu() {
        viewerContextMenu.popup(viewerRoot, width / 2, height / 2)
    }

    Fling {
        id: momentum
        onMoved: function(dx, dy) { viewerRoot.panByPixels(dx, dy) }
    }

    // Two-finger scrolling pans a zoomed photo; on one that fits, a sideways swipe
    // goes to the previous / next photo (once per swipe).
    property real swipeDistance: 0
    property bool swipeDone: false

    Timer {
        id: swipeReset
        interval: 220
        onTriggered: {
            viewerRoot.swipeDistance = 0
            viewerRoot.swipeDone = false
        }
    }

    function touchpadScroll(event) {
        if (scaledWidth > width + 1 || scaledHeight > height + 1) {
            momentum.feed(event) // pans, with momentum once the fingers lift
            return
        }
        momentum.stop()
        const dx = event.pixelDelta.x
        const dy = event.pixelDelta.y
        swipeReset.restart()
        if (swipeDone || Math.abs(dx) < Math.abs(dy))
            return
        swipeDistance += dx
        if (Math.abs(swipeDistance) > Kirigami.Units.gridUnit * 5) {
            swipeDone = true
            if (swipeDistance > 0)
                AppController.moveLeft(0)
            else
                AppController.moveRight(0)
        }
    }

    function updateHoveredPixel(mx, my) {
        if (!viewerRoot.visible || nativeWidth <= 0 || nativeHeight <= 0 || effectiveScale <= 0) {
            hoveredPixelInfo = ""
            hoveredHexSwatch = ""
            return
        }
        let px = Math.floor((mx - imageScreenX) / effectiveScale)
        let py = Math.floor((my - imageScreenY) / effectiveScale)
        if (px < 0 || py < 0 || px >= nativeWidth || py >= nativeHeight) {
            hoveredPixelInfo = ""
            hoveredHexSwatch = ""
            return
        }
        let hex = AppController.samplePixelColor(px, py)
        hoveredHexSwatch = hex.length >= 7 ? hex.slice(0, 7) : ""
        hoveredPixelInfo = hex.length > 0
                           ? "(" + px + ", " + py + ") " + hex
                           : "(" + px + ", " + py + ")"
    }

    AppMenu {
        id: viewerContextMenu
        QQC2.MenuItem {
            text: viewerRoot.sc("Copy File", "copy_files")
            icon.name: "edit-copy"
            onTriggered: AppController.copySelectedFiles()
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("Copy Image Pixels", "copy_image")
            icon.name: "image-x-generic"
            onTriggered: AppController.copyImage()
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("Copy File Location", "copy_location")
            icon.name: "edit-copy-path"
            onTriggered: AppController.copyFileLocation()
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("Cut", "cut_files")
            icon.name: "edit-cut"
            onTriggered: AppController.cutSelectedFiles()
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("Paste", "paste_files")
            icon.name: "edit-paste"
            enabled: AppController.hasClipboardFiles
            onTriggered: Qt.callLater(function() { AppController.pasteFiles() })
        }
        QQC2.MenuSeparator {}
        ActionItem { command: "open_with" }
        ActionItem { command: "rename" }
        ActionItem { command: "move_to_trash" }
        ActionItem { command: "delete" }
        QQC2.MenuSeparator {}
        ActionItem { command: "new_folder" }
        ActionItem { command: "show_in_file_manager" }
        ActionItem { command: "properties" }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: viewerRoot.sc("Fit to Window", "zoom_fit")
            icon.name: "zoom-fit-best"
            onTriggered: AppController.resetZoomToFit()
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("100% Native Pixels", "zoom_100")
            icon.name: "zoom-original"
            onTriggered: AppController.setExplicitZoom(1.0)
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("200% Locked", "zoom_200")
            onTriggered: AppController.setExplicitZoom(2.0)
        }
        QQC2.MenuItem {
            text: viewerRoot.sc("800% Pixel Level", "zoom_800")
            onTriggered: AppController.setExplicitZoom(8.0)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: viewerRoot.sc("Return to Overview", "close_viewer")
            icon.name: "view-grid"
            onTriggered: Qt.callLater(function() { AppController.closeViewer() })
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "#14161a"
    }

    Canvas {
        id: alphaCheckerboard
        anchors.fill: parent
        visible: viewerRoot.visible && photoImage.status === Image.Ready
        antialiasing: false
        smooth: false

        Connections {
            target: viewerRoot
            function onImageScreenXChanged() { if (alphaCheckerboard.visible) alphaCheckerboard.requestPaint() }
            function onImageScreenYChanged() { if (alphaCheckerboard.visible) alphaCheckerboard.requestPaint() }
            function onScaledWidthChanged() { if (alphaCheckerboard.visible) alphaCheckerboard.requestPaint() }
            function onScaledHeightChanged() { if (alphaCheckerboard.visible) alphaCheckerboard.requestPaint() }
        }

        onVisibleChanged: if (visible) requestPaint()

        onPaint: {
            let ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            let left = Math.max(0, viewerRoot.imageScreenX)
            let top = Math.max(0, viewerRoot.imageScreenY)
            let right = Math.min(width, Math.ceil(viewerRoot.imageScreenX + viewerRoot.scaledWidth))
            let bottom = Math.min(height, Math.ceil(viewerRoot.imageScreenY + viewerRoot.scaledHeight))
            if (right <= left || bottom <= top)
                return

            let cell = 12
            ctx.fillStyle = "#1c1f25"
            ctx.fillRect(left, top, right - left, bottom - top)
            ctx.fillStyle = "#262a33"
            let startY = Math.floor(top / cell) * cell
            let startX = Math.floor(left / cell) * cell
            for (let yy = startY; yy < bottom; yy += cell) {
                let rowParity = Math.floor(yy / cell) & 1
                for (let xx = startX; xx < right; xx += cell) {
                    if (((Math.floor(xx / cell) + rowParity) & 1) === 1) {
                        let rx = Math.max(left, xx)
                        let ry = Math.max(top, yy)
                        let rw = Math.min(right, xx + cell) - rx
                        let rh = Math.min(bottom, yy + cell) - ry
                        if (rw > 0 && rh > 0) {
                            ctx.fillRect(rx, ry, rw, rh)
                        }
                    }
                }
            }
        }
    }

    Image {
        id: photoImage
        objectName: "viewerPhotoImage"
        source: viewerRoot.visible ? AppController.currentFullUrl : ""
        asynchronous: false
        cache: false
        smooth: false
        mipmap: false
        antialiasing: false
        fillMode: Image.Stretch

        x: viewerRoot.imageScreenX
        y: viewerRoot.imageScreenY
        width: viewerRoot.scaledWidth
        height: viewerRoot.scaledHeight

        onSourceChanged: {
            if (alphaCheckerboard.visible) alphaCheckerboard.requestPaint()
            if (gridOverlay.visible) gridOverlay.requestPaint()
        }
    }

    Canvas {
        id: gridOverlay
        anchors.fill: parent
        visible: viewerRoot.visible && AppController.showPixelGrid && viewerRoot.effectiveScale >= 6.0
        antialiasing: false
        smooth: false

        Connections {
            target: viewerRoot
            function onImageScreenXChanged() { if (gridOverlay.visible) gridOverlay.requestPaint() }
            function onImageScreenYChanged() { if (gridOverlay.visible) gridOverlay.requestPaint() }
            function onEffectiveScaleChanged() { if (gridOverlay.visible) gridOverlay.requestPaint() }
        }

        onVisibleChanged: if (visible) requestPaint()

        onPaint: {
            let ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            let step = viewerRoot.effectiveScale
            if (step < 6.0)
                return

            let left = Math.max(0, viewerRoot.imageScreenX)
            let top = Math.max(0, viewerRoot.imageScreenY)
            let right = Math.min(width, viewerRoot.imageScreenX + viewerRoot.scaledWidth)
            let bottom = Math.min(height, viewerRoot.imageScreenY + viewerRoot.scaledHeight)
            if (right <= left || bottom <= top)
                return

            let firstCol = Math.max(0, Math.ceil((left - viewerRoot.imageScreenX) / step))
            let lastCol = Math.min(viewerRoot.nativeWidth, Math.floor((right - viewerRoot.imageScreenX) / step))
            let firstRow = Math.max(0, Math.ceil((top - viewerRoot.imageScreenY) / step))
            let lastRow = Math.min(viewerRoot.nativeHeight, Math.floor((bottom - viewerRoot.imageScreenY) / step))

            ctx.strokeStyle = "rgba(180, 200, 230, 0.30)"
            ctx.lineWidth = 1
            ctx.beginPath()
            for (let c = firstCol; c <= lastCol; c++) {
                let xPos = Math.round(viewerRoot.imageScreenX + c * step) + 0.5
                ctx.moveTo(xPos, top)
                ctx.lineTo(xPos, bottom)
            }
            for (let r = firstRow; r <= lastRow; r++) {
                let yPos = Math.round(viewerRoot.imageScreenY + r * step) + 0.5
                ctx.moveTo(left, yPos)
                ctx.lineTo(right, yPos)
            }
            ctx.stroke()
        }
    }

    MouseArea {
        id: panMouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        cursorShape: pressed
                     ? Qt.ClosedHandCursor
                     : ((viewerRoot.scaledWidth > viewerRoot.width || viewerRoot.scaledHeight > viewerRoot.height)
                        ? Qt.OpenHandCursor
                        : Qt.CrossCursor)

        property real lastX: 0
        property real lastY: 0

        onPressed: function(mouse) {
            AppController.setTreeFocused(false)
            if (mouse.button === Qt.RightButton) {
                viewerContextMenu.popup()
                return
            }
            lastX = mouse.x
            lastY = mouse.y
        }

        onPositionChanged: function(mouse) {
            if (pressed && (mouse.buttons & (Qt.LeftButton | Qt.MiddleButton))) {
                let dx = mouse.x - lastX
                let dy = mouse.y - lastY
                lastX = mouse.x
                lastY = mouse.y
                viewerRoot.panByPixels(dx, dy)
            }
            viewerRoot.updateHoveredPixel(mouse.x, mouse.y)
        }

        onExited: {
            viewerRoot.hoveredPixelInfo = ""
            viewerRoot.hoveredHexSwatch = ""
        }

        onDoubleClicked: function(mouse) {
            if (mouse.button !== Qt.LeftButton)
                return
            Qt.callLater(function() {
                AppController.closeViewer()
            })
        }

        onWheel: function(wheel) {
            const touchpad = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                             || wheel.phase === Qt.ScrollEnd
            if (touchpad && !(wheel.modifiers & Qt.ControlModifier)) {
                viewerRoot.touchpadScroll(wheel)
            } else if (touchpad && wheel.angleDelta.y !== 0) {
                // Ctrl + two fingers: continuous, settling once the fingers pause
                if (!wheelSettle.running)
                    wheelSettle.startScale = viewerRoot.effectiveScale
                settle.stop()
                wheelSettle.anchor = Qt.point(wheel.x, wheel.y)
                viewerRoot.zoomTo(Math.max(0.05, Math.min(128, viewerRoot.effectiveScale
                                  * Math.pow(2, wheel.angleDelta.y / 240))), wheel.x, wheel.y)
                wheelSettle.restart()
            } else if (wheel.angleDelta.y !== 0) {
                // Each wheel notch eases to the next step
                viewerRoot.zoomStep(wheel.angleDelta.y > 0 ? 1 : -1, wheel.x, wheel.y)
            }
            viewerRoot.updateHoveredPixel(wheel.x, wheel.y)
            wheel.accepted = true
        }
    }

    Kirigami.ShadowedRectangle {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.largeSpacing
        radius: Kirigami.Units.cornerRadius
        color: Qt.rgba(0.11, 0.13, 0.16, 0.88)
        border.width: 1
        border.color: AppController.zoomMode === "explicit"
                      ? Kirigami.Theme.highlightColor
                      : Qt.rgba(1, 1, 1, 0.18)
        shadow.size: 10
        shadow.yOffset: 2
        shadow.color: Qt.rgba(0, 0, 0, 0.35)

        implicitWidth: osdRow.implicitWidth + Kirigami.Units.largeSpacing * 2
        implicitHeight: osdRow.implicitHeight + Kirigami.Units.mediumSpacing * 1.5

        RowLayout {
            id: osdRow
            anchors.centerIn: parent
            spacing: Kirigami.Units.mediumSpacing

            Kirigami.Icon {
                source: AppController.zoomMode === "explicit" ? "object-locked" : "zoom-fit-best"
                color: "#eff0f1"
                isMask: false
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
            }

            QQC2.Label {
                text: AppController.zoomMode === "explicit"
                      ? viewerRoot.effectivePercent + "% Locked"
                      : "Fit (" + viewerRoot.effectivePercent + "%)"
                color: AppController.zoomMode === "explicit" ? "#6ec6ff" : "#eff0f1"
                font.family: "monospace"
                font.pixelSize: 12
                font.bold: true
            }

            QQC2.Label {
                text: "• Nearest-Neighbor"
                color: "#a7b3c4"
                font.pixelSize: 11
            }

            Rectangle {
                visible: viewerRoot.hoveredHexSwatch.length === 7 && viewerRoot.effectiveScale >= 2.0
                Layout.preferredWidth: 12
                Layout.preferredHeight: 12
                radius: 2
                color: viewerRoot.hoveredHexSwatch.length === 7 ? viewerRoot.hoveredHexSwatch : "transparent"
                border.width: 1
                border.color: "#ffffff"
            }

            QQC2.Label {
                visible: viewerRoot.hoveredPixelInfo.length > 0 && viewerRoot.effectiveScale >= 2.0
                text: viewerRoot.hoveredPixelInfo
                color: "#e5ecf5"
                font.family: "monospace"
                font.pixelSize: 11
            }
        }
    }
}
