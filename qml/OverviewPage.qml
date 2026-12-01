pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami

// The overview. Layout, scrolling, zoom, selection state and the minimap are the
// C++ PhotoGrid and PhotoMinimap; this file only says how cards and headers look.
Item {
    id: overviewRoot
    objectName: "overviewPage"
    readonly property bool navView: true
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    readonly property bool contextMenuOpen: photoMenu.visible || folderMenu.visible || emptyMenu.visible

    property alias zoom: grid.zoom
    property alias imageFactor: grid.imageFactor
    property alias dropPath: grid.dropPath
    property real minimapWidth: 58
    readonly property Item minimapItem: minimapContainer
    readonly property bool mainFocused: KeyNav.mainFocused

    // "Label (shortcut)", following whatever is configured in the shortcuts dialog
    function sc(label, name) {
        const keys = AppController.shortcutRevision >= 0 ? AppController.shortcutLabel(name) : ""
        return keys.length > 0 ? label + " (" + keys + ")" : label
    }

    function startGesture(anchorY) { grid.startGesture(grid.mapFromItem(overviewRoot, 0, anchorY).y) }
    function finishZoom() { grid.finishZoom() }
    function finishImageZoom() { grid.finishImageZoom() }
    function nearestZoom(value) { return grid.nearestZoom(value) }
    function openContextMenu() { grid.openContextMenu() }
    function dropTargetAt(x, y) {
        const p = grid.mapFromItem(overviewRoot, x, y)
        return grid.dropTargetAt(p.x, p.y)
    }

    Rectangle {
        anchors.fill: parent
        color: Kirigami.Theme.backgroundColor
    }

    // ── Section header, one per folder shown ────────────────────────────────
    // Every property here is set by the grid; size and scale too.
    Component {
        id: headerComponent

        Item {
            id: rowDelegate
            // A folder that has just appeared fades in (the grid calls this). An
            // animator runs on the render thread: a busy GUI thread never holds it up.
            function appear() { headerAppear.restart() }
            OpacityAnimator { id: headerAppear; target: rowDelegate; from: 0; to: 1; duration: Kirigami.Units.shortDuration }
            onVisibleChanged: if (!visible) { headerAppear.stop(); opacity = 1 }
            property string heading
            property string folderPath
            property int directCount
            property bool isRoot
            property var childDirs: []
            property int sectionIndex
            property bool isCollapsed
            property bool isLoading
            property bool isFlattened
            property bool selected
            property bool current
            readonly property bool hasChips: !isCollapsed && childDirs.length > 0

            Rectangle {
                id: sectionHeaderCard
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: grid.restHeaderCardHeight + (rowDelegate.hasChips ? grid.restChipRowHeight : 0)
                radius: Kirigami.Units.cornerRadius
                readonly property bool navCursor: rowDelegate.visible && rowDelegate.current
                                                  && AppController.pendingPath.length === 0
                color: rowDelegate.selected
                       ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.20))
                       : (headerMouse.containsMouse
                          ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.08))
                          : Kirigami.Theme.alternateBackgroundColor)
                border.width: rowDelegate.selected ? 2 : 1
                border.color: rowDelegate.selected ? Kirigami.Theme.highlightColor
                                                   : Qt.alpha(Kirigami.Theme.textColor, 0.14)

                MouseArea {
                    id: headerMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor
                    onClicked: (mouse) => grid.folderClicked(rowDelegate.folderPath, mouse.button, mouse.modifiers)
                    onDoubleClicked: (mouse) => { if (mouse.button === Qt.LeftButton) grid.folderActivated(rowDelegate.folderPath) }
                }

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Kirigami.Units.mediumSpacing
                    anchors.rightMargin: Kirigami.Units.largeSpacing
                    spacing: Kirigami.Units.smallSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        // Collapse / expand (Alt+')
                        QQC2.ToolButton {
                            focusPolicy: Qt.NoFocus
                            implicitWidth: Math.round(26 * grid.restTextZoom)
                            implicitHeight: Math.round(26 * grid.restTextZoom)
                            icon.width: Math.round(Kirigami.Units.iconSizes.small * grid.restTextZoom)
                            icon.height: Math.round(Kirigami.Units.iconSizes.small * grid.restTextZoom)
                            icon.name: rowDelegate.isCollapsed ? "go-next" : "go-down"
                            QQC2.ToolTip.visible: hovered || visualFocus
                            QQC2.ToolTip.text: overviewRoot.sc(rowDelegate.isCollapsed ? "Expand Folder" : "Collapse Folder",
                                                               "collapse_folder")
                            onClicked: grid.toggleCollapsed(rowDelegate.folderPath)
                        }

                        // Gwenview-style + / − selection toggle; always occupies its slot
                        Rectangle {
                            id: folderSelectBtn
                            Layout.preferredWidth: Math.round(22 * grid.restTextZoom)
                            Layout.preferredHeight: Math.round(22 * grid.restTextZoom)
                            radius: width / 2
                            readonly property bool navTarget: true
                            opacity: rowDelegate.selected || headerMouse.containsMouse || folderSelMouse.containsMouse
                                     || KeyNav.focusItem === folderSelectBtn ? 1 : 0
                            color: rowDelegate.selected ? Kirigami.Theme.highlightColor
                                                        : Qt.alpha(Kirigami.Theme.backgroundColor, 0.85)
                            border.width: 1
                            border.color: rowDelegate.selected ? Kirigami.Theme.highlightColor
                                                               : Qt.alpha(Kirigami.Theme.textColor, 0.4)

                            QQC2.Label {
                                anchors.centerIn: parent
                                text: rowDelegate.selected ? "−" : "+"
                                color: rowDelegate.selected ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                                font.bold: true
                                font.pixelSize: Math.round(13 * grid.restTextZoom)
                            }

                            MouseArea {
                                id: folderSelMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: grid.toggleFolderSelected(rowDelegate.folderPath)
                            }
                        }

                        Kirigami.Icon {
                            source: rowDelegate.isRoot ? "folder-pictures" : "folder"
                            Layout.preferredWidth: Math.round(Kirigami.Units.iconSizes.smallMedium * grid.restTextZoom)
                            Layout.preferredHeight: Math.round(Kirigami.Units.iconSizes.smallMedium * grid.restTextZoom)
                        }

                        Kirigami.Heading {
                            level: 3
                            text: rowDelegate.heading
                            font.family: "monospace"
                            font.bold: true
                            font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.15 * grid.restTextZoom
                            color: rowDelegate.isRoot ? Kirigami.Theme.textColor : Kirigami.Theme.highlightColor
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }

                        QQC2.Label {
                            visible: rowDelegate.isRoot && rowDelegate.folderPath !== "aggregate:"
                            text: AppController.rootPath
                            font.pointSize: Kirigami.Theme.defaultFont.pointSize * grid.restTextZoom
                            color: Kirigami.Theme.disabledTextColor
                            elide: Text.ElideLeft
                            Layout.maximumWidth: Math.max(120, rowDelegate.width * 0.4)
                        }

                        Rectangle {
                            radius: height * 0.5
                            color: rowDelegate.isCollapsed ? Qt.alpha(Kirigami.Theme.neutralTextColor, 0.22)
                                                           : Qt.alpha(Kirigami.Theme.highlightColor, 0.16)
                            border.width: 1
                            border.color: rowDelegate.isCollapsed ? Qt.alpha(Kirigami.Theme.neutralTextColor, 0.45)
                                                                  : Qt.alpha(Kirigami.Theme.highlightColor, 0.35)
                            implicitWidth: badgeLabel.implicitWidth + Kirigami.Units.largeSpacing * 1.3
                            implicitHeight: badgeLabel.implicitHeight + Kirigami.Units.smallSpacing

                            QQC2.Label {
                                id: badgeLabel
                                anchors.centerIn: parent
                                text: (rowDelegate.directCount === 1 ? "1 photo" : rowDelegate.directCount + " photos")
                                      + (rowDelegate.isLoading ? " • loading" : "")
                                      + (rowDelegate.isFlattened && rowDelegate.folderPath !== "aggregate:" ? " • flattened" : "")
                                      + (rowDelegate.isCollapsed ? " • collapsed" : "")
                                font.pointSize: Kirigami.Theme.smallFont.pointSize * grid.restTextZoom
                            }
                        }
                    }

                    Kirigami.Separator {
                        visible: rowDelegate.hasChips
                        Layout.fillWidth: true
                    }

                    // One scrollable line keeps every header's height exact
                    ListView {
                        id: chipList
                        objectName: "chipList"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(Kirigami.Units.gridUnit * 1.6 * grid.restZoom)
                        visible: rowDelegate.hasChips
                        orientation: ListView.Horizontal
                        spacing: Kirigami.Units.smallSpacing
                        boundsBehavior: Flickable.StopAtBounds
                        clip: true
                        reuseItems: true
                        model: rowDelegate.hasChips ? rowDelegate.childDirs : []

                        delegate: Kirigami.Chip {
                            id: chip
                            required property var modelData
                            // Undetermined: still being read, no images found in it yet
                            readonly property bool waiting: modelData.loading === true
                            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                            closable: false
                            checkable: false
                            focusPolicy: Qt.NoFocus
                            icon.name: "folder"
                            text: modelData.name + "/"
                            height: Math.round(Kirigami.Units.gridUnit * 1.6 * grid.restZoom) - 2
                            font.pointSize: Kirigami.Theme.defaultFont.pointSize * grid.restTextZoom
                            opacity: waiting ? 0.7 : 1
                            onClicked: grid.openFolder(modelData.path)

                            // Only for folders that take a while: a quick one never flashes it
                            Timer {
                                id: slowTimer
                                interval: 200
                                running: chip.waiting
                                onTriggered: spinner.shown = true
                            }
                            onWaitingChanged: if (!waiting) spinner.shown = false
                            ListView.onPooled: { slowTimer.stop(); spinner.shown = false }

                            QQC2.BusyIndicator {
                                id: spinner
                                property bool shown: false
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.left: parent.left
                                anchors.leftMargin: Math.round(chip.height * 0.12)
                                width: Math.round(chip.height * 0.62)
                                height: width
                                running: shown
                                visible: opacity > 0
                                opacity: shown ? 1 : 0
                                Behavior on opacity { OpacityAnimator { duration: Kirigami.Units.shortDuration } }
                            }
                        }
                    }
                }
            }
        }
    }

    // ── Photo card, one per photo shown ─────────────────────────────────────
    Component {
        id: cardComponent

        Rectangle {
            id: photoCard
            // A card whose photo has just arrived fades in (the grid calls this), on
            // the render thread
            function appear() { cardAppear.restart() }
            OpacityAnimator { id: cardAppear; target: photoCard; from: 0; to: 1; duration: Kirigami.Units.shortDuration }
            onVisibleChanged: if (!visible) { cardAppear.stop(); opacity = 1 }
            property int photoIndex: -1
            property string fileName
            property string filePath
            property string thumbUrl
            property bool selected
            property bool current
            readonly property bool navCursor: current && AppController.pendingPath.length === 0

            radius: Kirigami.Units.cornerRadius
            color: selected ? Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.24))
                            : (tileMouse.containsMouse ? Kirigami.Theme.alternateBackgroundColor
                                                       : Kirigami.Theme.backgroundColor)
            border.width: selected ? 2 : 1
            border.color: selected ? Kirigami.Theme.highlightColor
                                   : (tileMouse.containsMouse ? Qt.alpha(Kirigami.Theme.highlightColor, 0.45)
                                                              : Qt.alpha(Kirigami.Theme.textColor, 0.16))

            Rectangle {
                id: thumbWell
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: grid.restCardPadding
                height: grid.restCardSize - grid.restCardPadding * 2
                radius: Math.max(2, Kirigami.Units.cornerRadius - 2)
                color: "#16181d"

                // Placeholder until the thumbnail has been read
                Kirigami.Icon {
                    anchors.centerIn: parent
                    width: Math.min(parent.width, parent.height) * 0.4
                    height: width
                    visible: thumbImage.status !== Image.Ready
                    source: "image-x-generic-symbolic"
                    isMask: true
                    color: "#8a8f99"
                    opacity: 0.6
                }

                // Enlarged photos stay pixel-exact (nearest neighbour); reduced ones
                // are filtered, which keeps them free of jagged artifacts
                Image {
                    id: thumbImage
                    anchors.fill: parent
                    anchors.margins: Math.min(2, grid.restCardPadding)
                    source: photoCard.thumbUrl
                    sourceSize.width: grid.thumbSize
                    sourceSize.height: grid.thumbSize
                    retainWhileLoading: true
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    cache: true
                    smooth: implicitWidth > paintedWidth + 1
                    opacity: status === Image.Ready ? 1 : 0
                    Behavior on opacity { OpacityAnimator { duration: Kirigami.Units.shortDuration } }
                }
            }

            QQC2.Label {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: Kirigami.Units.smallSpacing + 2
                anchors.rightMargin: Kirigami.Units.smallSpacing + 2
                anchors.bottomMargin: Kirigami.Units.smallSpacing
                text: photoCard.fileName
                visible: grid.restCaptionRoom > 0
                opacity: grid.restCaptionRoom
                font.pointSize: Kirigami.Theme.smallFont.pointSize * grid.restTextZoom
                font.bold: photoCard.selected || photoCard.current
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideMiddle
            }

            MouseArea {
                id: tileMouse
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: Qt.PointingHandCursor
                onClicked: (mouse) => grid.photoClicked(photoCard.photoIndex, mouse.button, mouse.modifiers)
                onDoubleClicked: (mouse) => { if (mouse.button === Qt.LeftButton) grid.photoActivated(photoCard.photoIndex) }
            }

            // Gwenview-style corner + / − selection button
            Rectangle {
                id: cornerPlusBtn
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.margins: 8
                width: 24
                height: 24
                radius: 12
                z: 4
                // Tab reaches it on the card under the cursor
                readonly property bool navTarget: photoCard.current
                readonly property bool shown: photoCard.selected || tileMouse.containsMouse || plusMouse.containsMouse
                                              || KeyNav.focusItem === cornerPlusBtn
                visible: (shown || photoCard.current) && grid.restCell >= 70
                opacity: shown ? 1 : 0
                color: photoCard.selected ? Kirigami.Theme.highlightColor : Qt.rgba(0.10, 0.12, 0.15, 0.85)
                border.width: 1.5
                border.color: photoCard.selected ? "#ffffff" : Qt.rgba(1, 1, 1, 0.72)

                QQC2.Label {
                    anchors.centerIn: parent
                    text: photoCard.selected ? "−" : "+"
                    color: "#ffffff"
                    font.bold: true
                    font.pixelSize: 15
                }

                MouseArea {
                    id: plusMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: grid.togglePhotoSelected(photoCard.photoIndex)
                }
            }
        }
    }

    // ── Overlays the grid positions ──────────────────────────────────────────
    // The prime cursor's outline; a faint shadow while the view has not the keyboard
    Component {
        id: cursorComponent
        Rectangle {
            objectName: "cursorRing"
            radius: Kirigami.Units.cornerRadius + 2
            color: "transparent"
            border.width: overviewRoot.mainFocused ? 3 : 2
            border.color: Qt.alpha(Kirigami.Theme.highlightColor, overviewRoot.mainFocused ? 1 : 0.35)
        }
    }
    // The folder a file drag is over
    Component {
        id: dropComponent
        Rectangle {
            radius: Kirigami.Units.cornerRadius
            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.18)
            border.width: 2
            border.color: Kirigami.Theme.highlightColor
        }
    }
    Component {
        id: bandComponent
        Rectangle {
            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.2)
            border.width: 1
            border.color: Kirigami.Theme.highlightColor
        }
    }

    Connections {
        target: grid
        function onPhotoMenuRequested(index, path, x, y, atPointer) {
            photoMenu.targetIndex = index
            photoMenu.targetPath = path
            if (atPointer) photoMenu.popup()
            else photoMenu.popup(grid, x, y)
        }
        function onFolderMenuRequested(path, isRoot, collapsed, flattened, x, y, atPointer) {
            folderMenu.targetFolderPath = path
            folderMenu.targetIsRoot = isRoot
            folderMenu.targetCollapsed = collapsed
            folderMenu.targetFlattened = flattened
            if (atPointer) folderMenu.popup()
            else folderMenu.popup(grid, x, y)
        }
        function onEmptyMenuRequested(x, y, atPointer) {
            if (atPointer) emptyMenu.popup()
            else emptyMenu.popup(grid, x, y)
        }
    }

    // ── Touchpad / touchscreen pinch: zoom the view ──────────────────────────
    PinchHandler {
        target: null
        property real startZoom: 1
        onActiveChanged: {
            if (active) {
                startZoom = grid.zoom
                grid.startGesture(grid.mapFromItem(overviewRoot, centroid.position).y)
            } else if (grid.resizing) {
                grid.finishZoom()
            }
        }
        onActiveScaleChanged: if (active) grid.zoom = startZoom * activeScale
    }

    // ── Context Menus (Photo, Folder, Empty Area) ────────────────────────────
    AppMenu {
        id: photoMenu
        property int targetIndex: -1
        property string targetPath: ""

        QQC2.MenuItem {
            text: overviewRoot.sc("View Photo", "view_photo")
            icon.name: "view-preview"
            onTriggered: {
                const idx = photoMenu.targetIndex
                Qt.callLater(function() { AppController.openPhotoAt(idx) })
            }
        }
        QQC2.MenuItem {
            text: (AppController.selectionRevision >= 0 && AppController.isPhotoSelected(photoMenu.targetIndex))
                  ? "Remove from Selection"
                  : "Add to Selection"
            icon.name: (AppController.selectionRevision >= 0 && AppController.isPhotoSelected(photoMenu.targetIndex))
                       ? "list-remove"
                       : "list-add"
            onTriggered: AppController.togglePhotoSelection(photoMenu.targetIndex)
        }
        QQC2.MenuSeparator {}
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
            text: overviewRoot.sc("Aggregate Selection", "aggregate_recursive")
            icon.name: "view-list-icons"
            onTriggered: Qt.callLater(function() { AppController.aggregateSelection(true) })
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Copy Image Pixels", "copy_image")
            icon.name: "image-x-generic"
            onTriggered: AppController.copyImageAt(photoMenu.targetPath)
        }
        QQC2.MenuItem {
            text: AppController.selectedCount > 1
                  ? overviewRoot.sc("Copy " + AppController.selectedCount + " Selected Items", "copy_files")
                  : overviewRoot.sc("Copy File", "copy_files")
            icon.name: "edit-copy"
            onTriggered: AppController.copySelectedFiles()
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Copy File Location", "copy_location")
            icon.name: "edit-copy-path"
            onTriggered: AppController.copyFileLocation()
        }
        QQC2.MenuItem {
            text: AppController.selectedCount > 1
                  ? overviewRoot.sc("Cut " + AppController.selectedCount + " Selected Items", "cut_files")
                  : overviewRoot.sc("Cut", "cut_files")
            icon.name: "edit-cut"
            onTriggered: AppController.cutSelectedFiles()
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Paste", "paste_files")
            icon.name: "edit-paste"
            enabled: AppController.hasClipboardFiles
            onTriggered: Qt.callLater(function() { AppController.pasteFiles() })
        }
    }

    AppMenu {
        id: folderMenu
        property string targetFolderPath: ""
        property bool targetIsRoot: false
        property bool targetCollapsed: false
        property bool targetFlattened: false

        QQC2.MenuItem {
            visible: !folderMenu.targetIsRoot
            text: "Open Folder"
            icon.name: "folder-open"
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { AppController.openDirectory(p) })
            }
        }
        QQC2.MenuItem {
            text: overviewRoot.sc(folderMenu.targetCollapsed ? "Expand Folder" : "Collapse Folder", "collapse_folder")
            icon.name: folderMenu.targetCollapsed ? "go-down" : "go-up"
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { AppController.toggleFolderCollapsed(p) })
            }
        }
        QQC2.MenuItem {
            text: (AppController.selectionRevision >= 0 && AppController.isFolderSelected(folderMenu.targetFolderPath))
                  ? "Remove Folder from Selection"
                  : "Add Folder to Selection"
            icon.name: "list-add"
            onTriggered: AppController.toggleFolderSelection(folderMenu.targetFolderPath)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: overviewRoot.sc("Copy Folder", "copy_files")
            icon.name: "edit-copy"
            onTriggered: AppController.copySinglePath(folderMenu.targetFolderPath)
        }
        QQC2.MenuItem {
            text: "Flatten Subfolders"
            icon.name: "view-list-details"
            checkable: true
            checked: folderMenu.targetFlattened
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { AppController.toggleFlattened(p) })
            }
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Aggregate Selection (With Subfolders)", "aggregate_recursive")
            icon.name: "view-list-icons"
            onTriggered: Qt.callLater(function() { AppController.aggregateSelection(true) })
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Aggregate Selection (Direct Images)", "aggregate_direct")
            icon.name: "view-list-icons"
            onTriggered: Qt.callLater(function() { AppController.aggregateSelection(false) })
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
            text: "Copy Folder Location"
            icon.name: "edit-copy-path"
            onTriggered: AppController.copyFileLocationFor(folderMenu.targetFolderPath)
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Cut Folder", "cut_files")
            icon.name: "edit-cut"
            onTriggered: AppController.cutSinglePath(folderMenu.targetFolderPath)
        }
        QQC2.MenuItem {
            text: "Paste Into This Folder"
            icon.name: "edit-paste"
            enabled: AppController.hasClipboardFiles
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { AppController.pasteFilesInto(p) })
            }
        }
    }

    AppMenu {
        id: emptyMenu
        ActionItem { command: "new_folder" }
        ActionItem { command: "undo_file" }
        ActionItem { command: "show_hidden" }
        ActionItem { command: "select_all" }
        ActionItem { command: "properties" }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: overviewRoot.sc("Paste", "paste_files")
            icon.name: "edit-paste"
            enabled: AppController.hasClipboardFiles
            onTriggered: Qt.callLater(function() { AppController.pasteFiles() })
        }
        QQC2.MenuItem {
            text: overviewRoot.sc("Refresh", "refresh")
            icon.name: "view-refresh"
            onTriggered: Qt.callLater(function() { AppController.refresh() })
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── Undoable Multi-Selection Cleared Banner ──────────────────────────
        Kirigami.InlineMessage {
            id: clearedBanner
            Layout.fillWidth: true
            Layout.margins: visible ? Kirigami.Units.smallSpacing : 0
            visible: AppController.clearedBannerVisible
            type: Kirigami.MessageType.Information
            // No built-in close button: it assigns `visible`, which breaks the
            // binding above and stops the banner from ever appearing again.
            text: "Multi-selection cleared (" + AppController.clearedSelectionCount + " items)."

            actions: [
                Kirigami.Action {
                    icon.name: "edit-undo"
                    text: overviewRoot.sc("Restore", "restore_selection")
                    onTriggered: AppController.undoSelection()
                },
                Kirigami.Action {
                    icon.name: "notifications-disabled"
                    text: "Don't show again"
                    onTriggered: AppController.setShowClearSelectionBanner(false)
                },
                Kirigami.Action {
                    icon.name: "dialog-close"
                    text: "Dismiss"
                    onTriggered: AppController.dismissClearedBanner()
                }
            ]
        }

        // ── The grid and its minimap ─────────────────────────────────────────
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: Math.min(parent.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 28)
                visible: !AppController.loading && AppController.totalPhotos === 0
                         && AppController.totalSections <= 1
                icon.name: AppController.searchQuery.length > 0 ? "search" : "folder-pictures"
                text: {
                    if (AppController.searchQuery.length > 0)
                        return "No photos matching \"" + AppController.searchQuery + "\""
                    return AppController.recursive
                           ? "No photos in \"" + AppController.rootName + "\" or its subfolders"
                           : "No direct photos in \"" + AppController.rootName + "\""
                }
                helpfulAction: Kirigami.Action {
                    icon.name: "folder-open"
                    text: "Open Folder…"
                    onTriggered: AppController.triggerAction("open_folder")
                }
                explanation: AppController.canGoUp
                             ? "Press Alt+Up for the parent folder, R to toggle recursive ls-R mode, or Ctrl+O to open another folder."
                             : "Press Ctrl+O or Ctrl+L to open a folder containing images."
            }

            PhotoGrid {
                id: grid
                objectName: "overviewListView"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: minimapContainer.left
                anchors.leftMargin: Kirigami.Units.largeSpacing
                anchors.rightMargin: Kirigami.Units.smallSpacing
                controller: AppController
                headerDelegate: headerComponent
                cardDelegate: cardComponent
                cursorDelegate: cursorComponent
                dropDelegate: dropComponent
                bandDelegate: bandComponent
                gridUnit: Kirigami.Units.gridUnit
                smallSpacing: Kirigami.Units.smallSpacing
                mediumSpacing: Kirigami.Units.mediumSpacing
                largeSpacing: Kirigami.Units.largeSpacing
                animationDuration: Kirigami.Units.longDuration
                animate: Window.window === null || Window.window.animate !== false
            }

            // ── Minimap scrollbar ────────────────────────────────────────────
            Rectangle {
                id: minimapContainer
                objectName: "minimapScrollbar"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: overviewRoot.minimapWidth
                color: Kirigami.Theme.alternateBackgroundColor

                Kirigami.Separator {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                }

                PhotoMinimap {
                    id: minimap
                    anchors.fill: parent
                    grid: grid
                    highlightColor: Kirigami.Theme.highlightColor
                    textColor: Kirigami.Theme.textColor
                    neutralColor: Kirigami.Theme.neutralTextColor
                }

                // The visible slice of the overview
                Rectangle {
                    objectName: "minimapLens"
                    x: 1
                    width: parent.width - 2
                    visible: minimap.lensVisible
                    y: minimap.lensY
                    height: minimap.lensHeight
                    radius: 3
                    color: Qt.alpha(Kirigami.Theme.highlightColor, minimap.pressed ? 0.30 : 0.18)
                    border.width: 1
                    border.color: Kirigami.Theme.highlightColor
                }

                // Which folder is under the pointer
                Rectangle {
                    visible: minimap.hoverHeading.length > 0
                    anchors.right: parent.left
                    anchors.rightMargin: 8
                    y: Math.max(4, Math.min(parent.height - height - 4, minimap.hoverY - height * 0.5))
                    radius: Kirigami.Units.cornerRadius
                    color: Kirigami.Theme.backgroundColor
                    border.width: 1
                    border.color: Kirigami.Theme.highlightColor
                    implicitWidth: tipText.implicitWidth + 16
                    implicitHeight: tipText.implicitHeight + 10

                    QQC2.Label {
                        id: tipText
                        anchors.centerIn: parent
                        font.family: "monospace"
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        text: minimap.hoverHeading
                    }
                }
            }
        }
    }
}
