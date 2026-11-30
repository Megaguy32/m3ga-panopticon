import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: viewerRoot
    objectName: "photoViewerPage"
    clip: true

    readonly property bool contextMenuOpen: viewerContextMenu.visible

    property string hoveredPixelInfo: ""
    property string hoveredHexSwatch: ""

    readonly property int nativeWidth: photoImage.implicitWidth > 0
                                       ? photoImage.implicitWidth
                                       : Math.max(1, appController.currentImageWidth)
    readonly property int nativeHeight: photoImage.implicitHeight > 0
                                        ? photoImage.implicitHeight
                                        : Math.max(1, appController.currentImageHeight)

    readonly property real fitScale: {
        let vw = Math.max(1, viewerRoot.width)
        let vh = Math.max(1, viewerRoot.height)
        return Math.min(vw / nativeWidth, vh / nativeHeight)
    }

    readonly property real effectiveScale: appController.zoomMode === "explicit"
                                           ? appController.zoomFactor
                                           : fitScale

    readonly property int effectivePercent: Math.max(1, Math.round(effectiveScale * 100))

    readonly property real scaledWidth: nativeWidth * effectiveScale
    readonly property real scaledHeight: nativeHeight * effectiveScale

    readonly property int imageScreenX: {
        if (scaledWidth <= viewerRoot.width) {
            return Math.round((viewerRoot.width - scaledWidth) * 0.5)
        }
        let rawX = viewerRoot.width * 0.5 - appController.panNormX * scaledWidth
        return Math.round(Math.max(viewerRoot.width - scaledWidth, Math.min(0, rawX)))
    }

    readonly property int imageScreenY: {
        if (scaledHeight <= viewerRoot.height) {
            return Math.round((viewerRoot.height - scaledHeight) * 0.5)
        }
        let rawY = viewerRoot.height * 0.5 - appController.panNormY * scaledHeight
        return Math.round(Math.max(viewerRoot.height - scaledHeight, Math.min(0, rawY)))
    }

    Connections {
        target: appController
        function onViewerZoomStepRequested(multiplier) {
            viewerRoot.zoomAroundPoint(multiplier, viewerRoot.width * 0.5, viewerRoot.height * 0.5)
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
        appController.setPanNorm(nx, ny)
    }

    function zoomAroundPoint(multiplier, anchorX, anchorY) {
        let oldScale = Math.max(0.01, effectiveScale)
        let oldScaledW = nativeWidth * oldScale
        let oldScaledH = nativeHeight * oldScale

        let u = oldScaledW > 0 ? Math.max(0.0, Math.min(1.0, (anchorX - imageScreenX) / oldScaledW)) : 0.5
        let v = oldScaledH > 0 ? Math.max(0.0, Math.min(1.0, (anchorY - imageScreenY) / oldScaledH)) : 0.5

        appController.stepZoom(oldScale, multiplier)

        let newScale = appController.zoomFactor
        let newScaledW = nativeWidth * newScale
        let newScaledH = nativeHeight * newScale

        let desiredImgX = anchorX - u * newScaledW
        let desiredImgY = anchorY - v * newScaledH

        let nx = clampNormForAxis((viewerRoot.width * 0.5 - desiredImgX) / newScaledW, viewerRoot.width, newScaledW)
        let ny = clampNormForAxis((viewerRoot.height * 0.5 - desiredImgY) / newScaledH, viewerRoot.height, newScaledH)
        appController.setPanNorm(nx, ny)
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
        let hex = appController.samplePixelColor(px, py)
        hoveredHexSwatch = hex.length >= 7 ? hex.slice(0, 7) : ""
        hoveredPixelInfo = hex.length > 0
                           ? "(" + px + ", " + py + ") " + hex
                           : "(" + px + ", " + py + ")"
    }

    QQC2.Menu {
        id: viewerContextMenu
        QQC2.MenuItem {
            text: "Copy Image (Ctrl+C)"
            icon.name: "image-x-generic"
            onTriggered: appController.copyImage()
        }
        QQC2.MenuItem {
            text: "Copy File"
            icon.name: "edit-copy"
            onTriggered: appController.copySelectedFiles()
        }
        QQC2.MenuItem {
            text: "Copy File Location (Ctrl+Alt+C)"
            icon.name: "edit-copy-path"
            onTriggered: appController.copyFileLocation()
        }
        QQC2.MenuItem {
            text: "Cut (Ctrl+X)"
            icon.name: "edit-cut"
            onTriggered: appController.cutSelectedFiles()
        }
        QQC2.MenuItem {
            text: "Paste (Ctrl+V)"
            icon.name: "edit-paste"
            enabled: appController.hasClipboardFiles
            onTriggered: Qt.callLater(function() { appController.pasteFiles() })
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: "Fit to Window (0)"
            icon.name: "zoom-fit-best"
            onTriggered: appController.resetZoomToFit()
        }
        QQC2.MenuItem {
            text: "100% Native Pixels (1)"
            icon.name: "zoom-original"
            onTriggered: appController.setExplicitZoom(1.0)
        }
        QQC2.MenuItem {
            text: "200% Locked (2)"
            onTriggered: appController.setExplicitZoom(2.0)
        }
        QQC2.MenuItem {
            text: "800% Pixel Level (8)"
            onTriggered: appController.setExplicitZoom(8.0)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: "Return to Overview (Esc)"
            icon.name: "view-grid"
            onTriggered: Qt.callLater(function() { appController.closeViewer() })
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
        source: viewerRoot.visible ? appController.currentFullUrl : ""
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
        visible: viewerRoot.visible && appController.showPixelGrid && viewerRoot.effectiveScale >= 6.0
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
            appController.setTreeFocused(false)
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
                appController.closeViewer()
            })
        }

        onWheel: function(wheel) {
            let factor = wheel.angleDelta.y > 0 ? 1.25 : (1.0 / 1.25)
            viewerRoot.zoomAroundPoint(factor, wheel.x, wheel.y)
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
        border.color: appController.zoomMode === "explicit"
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
                source: appController.zoomMode === "explicit" ? "object-locked" : "zoom-fit-best"
                color: "#eff0f1"
                isMask: false
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
            }

            Text {
                text: appController.zoomMode === "explicit"
                      ? viewerRoot.effectivePercent + "% Locked"
                      : "Fit (" + viewerRoot.effectivePercent + "%)"
                color: appController.zoomMode === "explicit" ? "#6ec6ff" : "#eff0f1"
                font.family: "monospace"
                font.pixelSize: 12
                font.bold: true
            }

            Text {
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

            Text {
                visible: viewerRoot.hoveredPixelInfo.length > 0 && viewerRoot.effectiveScale >= 2.0
                text: viewerRoot.hoveredPixelInfo
                color: "#e5ecf5"
                font.family: "monospace"
                font.pixelSize: 11
            }
        }
    }
}
