import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: overviewRoot
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    readonly property bool contextMenuOpen: photoMenu.visible || folderMenu.visible || emptyMenu.visible

    Rectangle {
        anchors.fill: parent
        color: Kirigami.Theme.backgroundColor
    }

    // Debounce width changes so ListView never resets mid-layout on Wayland configure events
    Timer {
        id: widthSyncTimer
        interval: 16
        repeat: false
        onTriggered: {
            if (overviewRoot.width > 0) {
                appController.setViewportWidth(Math.floor(overviewRoot.width))
            }
        }
    }

    onWidthChanged: {
        if (width > 0) {
            widthSyncTimer.restart()
        }
    }

    Component.onCompleted: {
        if (width > 0) {
            Qt.callLater(function() {
                if (overviewRoot.width > 0) {
                    appController.setViewportWidth(Math.floor(overviewRoot.width))
                }
            })
        }
    }

    Connections {
        target: appController
        function onEnsureVisibleRequested(photoListRow, headerListRow) {
            if (sectionListView.count <= 0)
                return
            let firstVis = sectionListView.indexAt(16, sectionListView.contentY + 8)
            if (firstVis >= 0 && photoListRow <= firstVis && headerListRow >= 0 && photoListRow === headerListRow + 1) {
                sectionListView.positionViewAtIndex(headerListRow, ListView.Beginning)
            } else {
                sectionListView.positionViewAtIndex(photoListRow, ListView.Contain)
            }
        }
        function onScrollToRowAtTopRequested(listRow) {
            if (sectionListView.count > 0 && listRow >= 0 && listRow < sectionListView.count) {
                sectionListView.positionViewAtIndex(listRow, ListView.Beginning)
            }
        }
        function onAdjustCellSizeRequested(delta) {
            appController.setCellSize(appController.cellSize + delta, Math.floor(overviewRoot.width))
        }
        function onMinimapChanged() {
            minimapCanvas.refreshRows()
        }
    }

    // ── Context Menus (Photo, Folder, Empty Area) ────────────────────────────
    QQC2.Menu {
        id: photoMenu
        property int targetIndex: -1
        property string targetPath: ""

        QQC2.MenuItem {
            text: "View Photo (Enter)"
            icon.name: "view-preview"
            onTriggered: {
                const idx = photoMenu.targetIndex
                Qt.callLater(function() { appController.openPhotoAt(idx) })
            }
        }
        QQC2.MenuItem {
            text: (appController.selectionRevision >= 0 && appController.isPhotoSelected(photoMenu.targetIndex))
                  ? "Remove from Selection"
                  : "Add to Selection"
            icon.name: (appController.selectionRevision >= 0 && appController.isPhotoSelected(photoMenu.targetIndex))
                       ? "list-remove"
                       : "list-add"
            onTriggered: appController.togglePhotoSelection(photoMenu.targetIndex)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: "Copy Image (Ctrl+Shift+C)"
            icon.name: "image-x-generic"
            onTriggered: appController.copyImageAt(photoMenu.targetPath)
        }
        QQC2.MenuItem {
            text: appController.selectedCount > 1
                  ? "Copy " + appController.selectedCount + " Selected Items (Ctrl+C)"
                  : "Copy File (Ctrl+C)"
            icon.name: "edit-copy"
            onTriggered: appController.copySelectedFiles()
        }
        QQC2.MenuItem {
            text: "Copy File Location (Ctrl+Alt+C)"
            icon.name: "edit-copy-path"
            onTriggered: appController.copyFileLocation()
        }
        QQC2.MenuItem {
            text: appController.selectedCount > 1
                  ? "Cut " + appController.selectedCount + " Selected Items (Ctrl+X)"
                  : "Cut (Ctrl+X)"
            icon.name: "edit-cut"
            onTriggered: appController.cutSelectedFiles()
        }
        QQC2.MenuItem {
            text: "Paste (Ctrl+V)"
            icon.name: "edit-paste"
            enabled: appController.hasClipboardFiles
            onTriggered: Qt.callLater(function() { appController.pasteFiles() })
        }
    }

    QQC2.Menu {
        id: folderMenu
        property string targetFolderPath: ""
        property bool targetIsRoot: false
        property bool targetCollapsed: false

        QQC2.MenuItem {
            visible: !folderMenu.targetIsRoot
            text: "Open Folder"
            icon.name: "folder-open"
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { appController.openDirectory(p) })
            }
        }
        QQC2.MenuItem {
            text: folderMenu.targetCollapsed ? "Expand Folder (Alt+')" : "Collapse Folder (Alt+')"
            icon.name: folderMenu.targetCollapsed ? "go-down" : "go-up"
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { appController.toggleFolderCollapsed(p) })
            }
        }
        QQC2.MenuItem {
            text: (appController.selectionRevision >= 0 && appController.isFolderSelected(folderMenu.targetFolderPath))
                  ? "Remove Folder from Selection"
                  : "Add Folder to Selection"
            icon.name: "list-add"
            onTriggered: appController.toggleFolderSelection(folderMenu.targetFolderPath)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: "Copy Folder (Ctrl+C)"
            icon.name: "edit-copy"
            onTriggered: appController.copySinglePath(folderMenu.targetFolderPath)
        }
        QQC2.MenuItem {
            text: "Copy Folder Location"
            icon.name: "edit-copy-path"
            onTriggered: appController.copyFileLocationFor(folderMenu.targetFolderPath)
        }
        QQC2.MenuItem {
            text: "Cut Folder (Ctrl+X)"
            icon.name: "edit-cut"
            onTriggered: appController.cutSinglePath(folderMenu.targetFolderPath)
        }
        QQC2.MenuItem {
            text: "Paste Into This Folder"
            icon.name: "edit-paste"
            enabled: appController.hasClipboardFiles
            onTriggered: {
                const p = folderMenu.targetFolderPath
                Qt.callLater(function() { appController.pasteFilesInto(p) })
            }
        }
    }

    QQC2.Menu {
        id: emptyMenu
        QQC2.MenuItem {
            text: "Paste (Ctrl+V)"
            icon.name: "edit-paste"
            enabled: appController.hasClipboardFiles
            onTriggered: Qt.callLater(function() { appController.pasteFiles() })
        }
        QQC2.MenuItem {
            text: "Refresh (F5)"
            icon.name: "view-refresh"
            onTriggered: Qt.callLater(function() { appController.refresh() })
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
            visible: appController.clearedBannerVisible
            type: Kirigami.MessageType.Information
            showCloseButton: true
            text: "Multi-selection cleared (" + appController.clearedSelectionCount + " items)."

            onVisibleChanged: {
                if (!visible && appController.clearedBannerVisible) {
                    appController.dismissClearedBanner()
                }
            }

            actions: [
                Kirigami.Action {
                    icon.name: "edit-undo"
                    text: "Restore (Ctrl+Shift+Z)"
                    onTriggered: appController.restoreClearedSelection()
                },
                Kirigami.Action {
                    icon.name: "notifications-disabled"
                    text: "Don't show again"
                    onTriggered: appController.setShowClearSelectionBanner(false)
                }
            ]
        }

        // ── Main Overview List + Minimap Scrollbar ───────────────────────────
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Right-click on empty background -> Paste / Refresh
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onClicked: function(mouse) {
                    appController.setTreeFocused(false)
                    emptyMenu.popup()
                }
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: Math.min(parent.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 28)
                visible: appController.totalPhotos === 0 && appController.totalSections <= 1
                icon.name: appController.searchQuery.length > 0 ? "search" : "folder-pictures"
                text: {
                    if (appController.searchQuery.length > 0)
                        return "No photos matching \"" + appController.searchQuery + "\""
                    return appController.recursive
                           ? "No photos in \"" + appController.rootName + "\" or its subfolders"
                           : "No direct photos in \"" + appController.rootName + "\""
                }
                explanation: appController.canGoUp
                             ? "Press Alt+Up for the parent folder, R to toggle recursive ls-R mode, or Ctrl+O to open another folder."
                             : "Press Ctrl+O or Ctrl+L to open a folder containing images."
            }

            ListView {
                id: sectionListView
                objectName: "overviewListView"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: minimapContainer.left
                anchors.leftMargin: Kirigami.Units.largeSpacing
                anchors.rightMargin: Kirigami.Units.smallSpacing
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                cacheBuffer: 900
                spacing: Kirigami.Units.mediumSpacing
                model: appController.rowModel

                header: Item { width: 1; height: Kirigami.Units.smallSpacing }
                footer: Item { width: 1; height: Kirigami.Units.gridUnit }

                delegate: Item {
                    id: rowDelegate
                    required property int index
                    required property string rowType
                    required property string heading
                    required property string folderPath
                    required property string folderName
                    required property int directCount
                    required property bool isRoot
                    required property var childDirs
                    required property var photos
                    required property int sectionIndex
                    required property bool isCollapsed

                    width: ListView.view ? ListView.view.width : overviewRoot.width - 84
                    height: rowType === "header"
                            ? sectionHeaderCard.implicitHeight + (sectionIndex > 0 ? Kirigami.Units.largeSpacing * 1.5 : Kirigami.Units.smallSpacing)
                            : appController.cellSize + Kirigami.Units.gridUnit * 1.8

                    // ── Selectable & Collapsible Kirigami ls -R Section Header
                    Kirigami.ShadowedRectangle {
                        id: sectionHeaderCard
                        visible: rowDelegate.rowType === "header"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        implicitHeight: headerLayout.implicitHeight + Kirigami.Units.largeSpacing * 1.4
                        radius: Kirigami.Units.cornerRadius

                        readonly property bool isSelected: appController.selectionRevision >= 0
                                                           && appController.isFolderSelected(rowDelegate.folderPath)
                        readonly property bool isCursor: appController.cursorFolderPath === rowDelegate.folderPath
                                                         && appController.cursorPhotoIndex < 0

                        color: isSelected
                               ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.20))
                               : (headerMouse.containsMouse
                                  ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.08))
                                  : Kirigami.Theme.alternateBackgroundColor)

                        border.width: (isSelected || isCursor) ? 2 : 1
                        border.color: isSelected
                                      ? Kirigami.Theme.highlightColor
                                      : (isCursor
                                         ? Qt.alpha(Kirigami.Theme.highlightColor, 0.75)
                                         : Qt.alpha(Kirigami.Theme.textColor, 0.14))

                        shadow.size: isSelected ? 6 : 4
                        shadow.yOffset: 1
                        shadow.color: Qt.rgba(0, 0, 0, 0.08)

                        MouseArea {
                            id: headerMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: function(mouse) {
                                appController.setTreeFocused(false)
                                if (mouse.button === Qt.RightButton) {
                                    if (!sectionHeaderCard.isSelected) {
                                        appController.clickFolder(rowDelegate.folderPath, 0)
                                    }
                                    folderMenu.targetFolderPath = rowDelegate.folderPath
                                    folderMenu.targetIsRoot = rowDelegate.isRoot
                                    folderMenu.targetCollapsed = rowDelegate.isCollapsed
                                    folderMenu.popup()
                                    return
                                }
                                let mode = (mouse.modifiers & Qt.ControlModifier) ? 1
                                           : ((mouse.modifiers & Qt.ShiftModifier) ? 2 : 0)
                                appController.clickFolder(rowDelegate.folderPath, mode)
                            }
                            onDoubleClicked: function(mouse) {
                                if (mouse.button !== Qt.LeftButton)
                                    return
                                if (!rowDelegate.isRoot && rowDelegate.folderPath.length > 0) {
                                    const targetDir = rowDelegate.folderPath
                                    Qt.callLater(function() {
                                        appController.openDirectory(targetDir)
                                    })
                                } else {
                                    const fp = rowDelegate.folderPath
                                    Qt.callLater(function() {
                                        appController.toggleFolderCollapsed(fp)
                                    })
                                }
                            }
                        }

                        ColumnLayout {
                            id: headerLayout
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: Kirigami.Units.mediumSpacing
                            anchors.rightMargin: Kirigami.Units.largeSpacing
                            spacing: Kirigami.Units.smallSpacing

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.smallSpacing

                                // Gwenview-style + / - selection toggle for the folder
                                Rectangle {
                                    id: folderSelectBtn
                                    Layout.preferredWidth: 22
                                    Layout.preferredHeight: 22
                                    radius: 11
                                    visible: sectionHeaderCard.isSelected || headerMouse.containsMouse || folderSelMouse.containsMouse
                                    color: sectionHeaderCard.isSelected
                                           ? Kirigami.Theme.highlightColor
                                           : Qt.alpha(Kirigami.Theme.backgroundColor, 0.85)
                                    border.width: 1
                                    border.color: sectionHeaderCard.isSelected
                                                  ? Kirigami.Theme.highlightColor
                                                  : Qt.alpha(Kirigami.Theme.textColor, 0.4)

                                    Text {
                                        anchors.centerIn: parent
                                        text: sectionHeaderCard.isSelected ? "−" : "+"
                                        color: sectionHeaderCard.isSelected ? "#ffffff" : Kirigami.Theme.textColor
                                        font.bold: true
                                        font.pixelSize: 13
                                    }

                                    MouseArea {
                                        id: folderSelMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            appController.setTreeFocused(false)
                                            appController.toggleFolderSelection(rowDelegate.folderPath)
                                        }
                                    }
                                }

                                // Collapse / Expand chevron button (Alt+')
                                QQC2.ToolButton {
                                    focusPolicy: Qt.NoFocus
                                    implicitWidth: 26
                                    implicitHeight: 26
                                    icon.name: rowDelegate.isCollapsed ? "go-next" : "go-down"
                                    QQC2.ToolTip.visible: hovered
                                    QQC2.ToolTip.text: rowDelegate.isCollapsed
                                                       ? "Expand Folder (Alt+')"
                                                       : "Collapse Folder (Alt+')"
                                    onClicked: {
                                        const fp = rowDelegate.folderPath
                                        Qt.callLater(function() {
                                            appController.toggleFolderCollapsed(fp)
                                        })
                                    }
                                }

                                Kirigami.Icon {
                                    source: rowDelegate.isRoot ? "folder-pictures" : "folder"
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                                }

                                Kirigami.Heading {
                                    level: 3
                                    text: rowDelegate.heading
                                    font.family: "monospace"
                                    font.bold: true
                                    color: rowDelegate.isRoot
                                           ? Kirigami.Theme.textColor
                                           : Kirigami.Theme.highlightColor
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }

                                QQC2.Label {
                                    visible: rowDelegate.isRoot
                                    text: appController.rootPath
                                    color: Kirigami.Theme.disabledTextColor
                                    elide: Text.ElideLeft
                                    Layout.maximumWidth: Math.max(120, rowDelegate.width * 0.4)
                                }

                                Rectangle {
                                    radius: height * 0.5
                                    color: rowDelegate.isCollapsed
                                           ? Qt.alpha(Kirigami.Theme.neutralTextColor, 0.22)
                                           : Qt.alpha(Kirigami.Theme.highlightColor, 0.16)
                                    border.width: 1
                                    border.color: rowDelegate.isCollapsed
                                                  ? Qt.alpha(Kirigami.Theme.neutralTextColor, 0.45)
                                                  : Qt.alpha(Kirigami.Theme.highlightColor, 0.35)
                                    implicitWidth: badgeLabel.implicitWidth + Kirigami.Units.largeSpacing * 1.3
                                    implicitHeight: badgeLabel.implicitHeight + Kirigami.Units.smallSpacing

                                    QQC2.Label {
                                        id: badgeLabel
                                        anchors.centerIn: parent
                                        text: {
                                            let base = rowDelegate.directCount === 1
                                                       ? "1 photo"
                                                       : rowDelegate.directCount + " photos"
                                            return rowDelegate.isCollapsed ? base + " • collapsed" : base
                                        }
                                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                                        color: Kirigami.Theme.textColor
                                    }
                                }
                            }

                            Kirigami.Separator {
                                visible: !rowDelegate.isCollapsed && rowDelegate.childDirs && rowDelegate.childDirs.length > 0
                                Layout.fillWidth: true
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.smallSpacing
                                visible: !rowDelegate.isCollapsed && rowDelegate.childDirs && rowDelegate.childDirs.length > 0

                                Repeater {
                                    model: (!rowDelegate.isCollapsed && rowDelegate.childDirs) ? rowDelegate.childDirs : []

                                    delegate: Kirigami.Chip {
                                        required property var modelData
                                        closable: false
                                        checkable: false
                                        focusPolicy: Qt.NoFocus
                                        icon.name: "folder"
                                        text: modelData.name + "/"
                                        onClicked: {
                                            const targetDir = modelData.path
                                            Qt.callLater(function() {
                                                appController.openDirectory(targetDir)
                                            })
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // ── N-Column Kirigami Photo Cards Row ────────────────────
                    Row {
                        visible: rowDelegate.rowType === "photos"
                        anchors.left: parent.left
                        anchors.top: parent.top
                        spacing: 10

                        Repeater {
                            model: rowDelegate.rowType === "photos" ? rowDelegate.photos : []

                            delegate: Kirigami.ShadowedRectangle {
                                id: photoCard
                                required property var modelData

                                readonly property bool isSelected: appController.selectionRevision >= 0
                                                                   && appController.isPhotoSelected(modelData.globalIndex)
                                readonly property bool isCursor: modelData.globalIndex === appController.cursorPhotoIndex

                                width: appController.cellSize
                                height: appController.cellSize + Kirigami.Units.gridUnit * 1.6
                                radius: Kirigami.Units.cornerRadius

                                color: isSelected
                                       ? Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.24))
                                       : (tileMouse.containsMouse
                                          ? Kirigami.Theme.alternateBackgroundColor
                                          : Kirigami.Theme.backgroundColor)

                                border.width: (isSelected || isCursor) ? 2 : 1
                                border.color: isSelected
                                              ? Kirigami.Theme.highlightColor
                                              : (isCursor
                                                 ? Qt.alpha(Kirigami.Theme.highlightColor, 0.85)
                                                 : (tileMouse.containsMouse
                                                    ? Qt.alpha(Kirigami.Theme.highlightColor, 0.45)
                                                    : Qt.alpha(Kirigami.Theme.textColor, 0.16)))

                                shadow.size: (isSelected || isCursor) ? 8 : 5
                                shadow.yOffset: 2
                                shadow.color: Qt.rgba(0, 0, 0, isSelected ? 0.18 : 0.10)

                                Rectangle {
                                    id: thumbWell
                                    anchors.top: parent.top
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.margins: Kirigami.Units.smallSpacing + 1
                                    height: appController.cellSize - Kirigami.Units.smallSpacing * 2
                                    radius: Math.max(2, Kirigami.Units.cornerRadius - 2)
                                    color: "#16181d"
                                    clip: true

                                    // STRICT nearest-neighbor: NEVER blurs, filters, or antialiases!
                                    Image {
                                        id: thumbImage
                                        anchors.fill: parent
                                        anchors.margins: 2
                                        source: photoCard.modelData.thumbUrl
                                        sourceSize.width: appController.cellSize * 2
                                        sourceSize.height: appController.cellSize * 2
                                        fillMode: Image.PreserveAspectFit
                                        asynchronous: true
                                        cache: false
                                        smooth: false
                                        mipmap: false
                                        antialiasing: false
                                    }
                                }

                                QQC2.Label {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    anchors.leftMargin: Kirigami.Units.smallSpacing + 2
                                    anchors.rightMargin: Kirigami.Units.smallSpacing + 2
                                    anchors.bottomMargin: Kirigami.Units.smallSpacing
                                    text: photoCard.modelData.fileName
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                    font.bold: photoCard.isSelected || photoCard.isCursor
                                    color: Kirigami.Theme.textColor
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideMiddle
                                }

                                MouseArea {
                                    id: tileMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: function(mouse) {
                                        appController.setTreeFocused(false)
                                        if (mouse.button === Qt.RightButton) {
                                            if (!photoCard.isSelected) {
                                                appController.clickPhoto(photoCard.modelData.globalIndex, 0)
                                            }
                                            photoMenu.targetIndex = photoCard.modelData.globalIndex
                                            photoMenu.targetPath = photoCard.modelData.filePath
                                            photoMenu.popup()
                                            return
                                        }
                                        let mode = (mouse.modifiers & Qt.ControlModifier) ? 1
                                                   : ((mouse.modifiers & Qt.ShiftModifier) ? 2 : 0)
                                        appController.clickPhoto(photoCard.modelData.globalIndex, mode)
                                    }
                                    onDoubleClicked: function(mouse) {
                                        if (mouse.button !== Qt.LeftButton)
                                            return
                                        const idx = photoCard.modelData.globalIndex
                                        Qt.callLater(function() {
                                            appController.openPhotoAt(idx)
                                        })
                                    }
                                }

                                // Gwenview-style corner + / − selection button!
                                Rectangle {
                                    id: cornerPlusBtn
                                    anchors.top: parent.top
                                    anchors.left: parent.left
                                    anchors.margins: 8
                                    width: 24
                                    height: 24
                                    radius: 12
                                    z: 4
                                    visible: photoCard.isSelected || tileMouse.containsMouse || plusMouse.containsMouse
                                    color: photoCard.isSelected
                                           ? Kirigami.Theme.highlightColor
                                           : Qt.rgba(0.10, 0.12, 0.15, 0.85)
                                    border.width: 1.5
                                    border.color: photoCard.isSelected ? "#ffffff" : Qt.rgba(1, 1, 1, 0.72)

                                    Text {
                                        anchors.centerIn: parent
                                        text: photoCard.isSelected ? "−" : "+"
                                        color: "#ffffff"
                                        font.bold: true
                                        font.pixelSize: 15
                                    }

                                    MouseArea {
                                        id: plusMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            appController.setTreeFocused(false)
                                            appController.togglePhotoSelection(photoCard.modelData.globalIndex)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ── Interactive Minimap Scrollbar ────────────────────────────────
            Rectangle {
                id: minimapContainer
                objectName: "minimapScrollbar"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: 58
                color: Kirigami.Theme.alternateBackgroundColor

                Kirigami.Separator {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                }

                Canvas {
                    id: minimapCanvas
                    anchors.fill: parent
                    anchors.leftMargin: 3
                    anchors.rightMargin: 3
                    anchors.topMargin: 4
                    anchors.bottomMargin: 4

                    property var rowsData: []

                    function refreshRows() {
                        rowsData = appController.minimapRows()
                        requestPaint()
                    }

                    Component.onCompleted: refreshRows()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()

                    onPaint: {
                        let ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        let rows = rowsData
                        if (!rows || rows.length === 0 || width <= 4 || height <= 4)
                            return

                        // Weighted vertical proportions matching headers vs photo rows
                        let totalWeight = 0
                        for (let i = 0; i < rows.length; i++) {
                            totalWeight += rows[i].isHeader ? 0.55 : 1.55
                        }
                        if (totalWeight <= 0)
                            return

                        let cols = Math.max(1, appController.columns)
                        let y = 0
                        for (let i = 0; i < rows.length; i++) {
                            let r = rows[i]
                            let w = r.isHeader ? 0.55 : 1.55
                            let h = Math.max(2, (w / totalWeight) * height)

                            if (r.isHeader) {
                                ctx.fillStyle = r.hasSelection
                                                ? Kirigami.Theme.highlightColor
                                                : (r.isCollapsed
                                                   ? Qt.alpha(Kirigami.Theme.neutralTextColor, 0.7)
                                                   : Qt.alpha(Kirigami.Theme.highlightColor, 0.65))
                                ctx.fillRect(1, y + 1, width - 2, Math.max(2, Math.min(4, h - 1)))
                            } else {
                                let pCount = Math.max(1, r.photoCount)
                                let gap = 1.5
                                let tileW = Math.max(2, (width - 2 - gap * (cols - 1)) / cols)
                                let tileH = Math.max(2, h - 2)
                                ctx.fillStyle = r.hasSelection
                                                ? Kirigami.Theme.highlightColor
                                                : Qt.alpha(Kirigami.Theme.textColor, 0.28)
                                for (let c = 0; c < pCount; c++) {
                                    ctx.fillRect(1 + c * (tileW + gap), y + 1, tileW, tileH)
                                }
                            }

                            if (r.isCursor) {
                                ctx.strokeStyle = Kirigami.Theme.highlightColor
                                ctx.lineWidth = 1.5
                                ctx.strokeRect(0.5, y + 0.5, width - 1, Math.max(2, h - 1))
                            }

                            y += (w / totalWeight) * height
                        }
                    }
                }

                // Translucent viewport lens rectangle showing visible slice of ListView
                Rectangle {
                    id: viewportLens
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 1
                    anchors.rightMargin: 1
                    y: Math.max(0, Math.min(parent.height - height, sectionListView.visibleArea.yPosition * parent.height))
                    height: Math.max(22, Math.min(parent.height, sectionListView.visibleArea.heightRatio * parent.height))
                    radius: 3
                    color: Qt.alpha(Kirigami.Theme.highlightColor, minimapMouse.pressed ? 0.30 : 0.18)
                    border.width: 1
                    border.color: Kirigami.Theme.highlightColor
                }

                // Hover tooltip showing which ls-R folder section is under cursor on minimap
                Kirigami.ShadowedRectangle {
                    id: minimapTooltip
                    visible: minimapMouse.containsMouse && minimapMouse.hoverHeading.length > 0
                    anchors.right: parent.left
                    anchors.rightMargin: 8
                    y: Math.max(4, Math.min(parent.height - height - 4, minimapMouse.mouseY - height * 0.5))
                    radius: Kirigami.Units.cornerRadius
                    color: Kirigami.Theme.backgroundColor
                    border.width: 1
                    border.color: Kirigami.Theme.highlightColor
                    shadow.size: 8
                    shadow.color: Qt.rgba(0, 0, 0, 0.25)
                    implicitWidth: mmTipText.implicitWidth + 16
                    implicitHeight: mmTipText.implicitHeight + 10

                    QQC2.Label {
                        id: mmTipText
                        anchors.centerIn: parent
                        font.family: "monospace"
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        text: minimapMouse.hoverHeading
                    }
                }

                MouseArea {
                    id: minimapMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                    property string hoverHeading: ""

                    function scrubToY(my) {
                        if (sectionListView.contentHeight <= sectionListView.height)
                            return
                        let ratio = Math.max(0.0, Math.min(1.0, my / Math.max(1, height)))
                        let maxY = Math.max(0, sectionListView.contentHeight - sectionListView.height)
                        sectionListView.contentY = ratio * maxY
                    }

                    function updateHoverLabel(my) {
                        let rows = minimapCanvas.rowsData
                        if (!rows || rows.length === 0) {
                            hoverHeading = ""
                            return
                        }
                        let ratio = Math.max(0.0, Math.min(0.999, my / Math.max(1, height)))
                        let idx = Math.floor(ratio * rows.length)
                        let r = rows[Math.max(0, Math.min(rows.length - 1, idx))]
                        hoverHeading = r.heading + " (" + r.directCount + ")"
                    }

                    onPressed: function(mouse) {
                        appController.setTreeFocused(false)
                        scrubToY(mouse.y)
                        updateHoverLabel(mouse.y)
                    }
                    onPositionChanged: function(mouse) {
                        updateHoverLabel(mouse.y)
                        if (pressed) {
                            scrubToY(mouse.y)
                        }
                    }
                    onExited: hoverHeading = ""
                }
            }
        }
    }

    WheelHandler {
        acceptedModifiers: Qt.ControlModifier
        onWheel: function(event) {
            let step = event.angleDelta.y > 0 ? 20 : -20
            appController.setCellSize(appController.cellSize + step, Math.floor(overviewRoot.width))
            event.accepted = true
        }
    }
}
