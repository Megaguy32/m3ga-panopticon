import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// The pixel-exact photo viewer. Zoom, pan, gestures and the overlays are the C++
// PhotoView; this file places the photo and declares the menu and readout.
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

    function openContextMenu() {
        viewerContextMenu.popup(viewerRoot, width / 2, height / 2)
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

    PhotoView {
        id: view
        anchors.fill: parent
        controller: AppController
        sourceWidth: photoImage.implicitWidth
        sourceHeight: photoImage.implicitHeight
        imageReady: photoImage.status === Image.Ready
        animationDuration: Kirigami.Units.longDuration
        gridUnit: Kirigami.Units.gridUnit
        onContextMenuRequested: viewerContextMenu.popup()

        // Strictly nearest-neighbour: never smoothed, filtered or antialiased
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
            x: view.imageX
            y: view.imageY
            width: view.scaledWidth
            height: view.scaledHeight
        }

        // Pinching zooms continuously, like Gwenview; letting go eases to the nearest step
        PinchHandler {
            target: null
            onActiveChanged: active ? view.startPinch() : view.endPinch(centroid.position.x, centroid.position.y)
            onActiveScaleChanged: if (active) view.pinchTo(activeScale, centroid.position.x, centroid.position.y)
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
                      ? view.effectivePercent + "% Locked"
                      : "Fit (" + view.effectivePercent + "%)"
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
                visible: view.hoveredHexSwatch.length === 7 && view.effectiveScale >= 2.0
                Layout.preferredWidth: 12
                Layout.preferredHeight: 12
                radius: 2
                color: view.hoveredHexSwatch.length === 7 ? view.hoveredHexSwatch : "transparent"
                border.width: 1
                border.color: "#ffffff"
            }

            QQC2.Label {
                visible: view.hoveredPixelInfo.length > 0 && view.effectiveScale >= 2.0
                text: view.hoveredPixelInfo
                color: "#e5ecf5"
                font.family: "monospace"
                font.pixelSize: 11
            }
        }
    }
}
