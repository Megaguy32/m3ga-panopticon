import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: rootWin
    visible: true
    width: 1280
    height: 820
    minimumWidth: 720
    minimumHeight: 480

    title: {
        if (appController.viewMode === "viewer" && appController.currentFileName.length > 0) {
            let zLabel = appController.zoomMode === "explicit"
                         ? viewerPage.effectivePercent + "% Locked"
                         : "Fit " + viewerPage.effectivePercent + "%"
            return appController.currentFileName + " [" + zLabel + "] — " + appController.rootName
        }
        return appController.rootName + " (" + appController.totalPhotos + " photos) — Photos Overview"
    }

    property bool editingPath: false
    readonly property bool modalOpen: settingsDialog.visible
                                      || pasteDestDialog.visible
                                      || appMenu.visible
                                      || shortcutsWindow.visible
                                      || treeMenuOpen
                                      || overviewPage.contextMenuOpen
                                      || viewerPage.contextMenuOpen

    property bool treeMenuOpen: false
    // Folder highlighted as the target of a drag
    property string dropPath: ""
    property var dropAreas: null

    // The folder under a point of the window, if dropping there makes sense
    function dropTargetAt(x, y) {
        const path = x < 0 || !dropAreas ? "" : dropAreas(x, y)
        dropPath = path
        return path
    }

    function restoreCanvasFocus() {
        editingPath = false
        canvasStage.forceActiveFocus()
    }

    // Status bar text that can be selected and copied
    component StatusText: TextInput {
        readOnly: true
        selectByMouse: true
        autoScroll: false
        clip: true
        color: Kirigami.Theme.textColor
        selectionColor: Kirigami.Theme.highlightColor
        selectedTextColor: Kirigami.Theme.highlightedTextColor
        activeFocusOnTab: false
        onTextChanged: cursorPosition = 0

        HoverHandler { cursorShape: Qt.IBeamCursor }
    }

    // "Label (shortcut)", following whatever is configured in the shortcuts dialog
    function sc(label, name) {
        const keys = appController.shortcutRevision >= 0 ? appController.shortcutLabel(name) : ""
        return keys.length > 0 ? label + " (" + keys + ")" : label
    }

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    pageStack.globalToolBar.showNavigationButtons: Kirigami.ApplicationHeaderStyle.NoNavigationButtons

    Connections {
        target: appController
        function onOpenFolderDialogRequested() {
            folderDialog.open()
        }
        function onFocusPathBarRequested() {
            pathTextField.text = appController.rootPath + "/"
            rootWin.editingPath = true
            pathTextField.forceActiveFocus()
            pathTextField.selectAll()
        }
        function onFocusSearchBarRequested() {
            searchField.forceActiveFocus()
            searchField.selectAll()
        }
        function onOpenShortcutsRequested() {
            shortcutsWindow.show()
            shortcutsWindow.raise()
            shortcutsWindow.requestActivate()
        }
        function onOpenSettingsRequested() {
            settingsDialog.open()
        }
        function onOpenMenuRequested() {
            mainPage.openAppMenu()
        }
        function onResizeModeRequested(active) {
            paneResizer.setActive(active)
        }
        function onContextMenuRequested() {
            mainPage.openContextMenu()
        }
        function onStatusToastRequested(msg) {
            rootWin.showPassiveNotification(msg, 2400)
        }
        function onPasteDestinationPromptRequested(candidates, isCut, fileCount) {
            pasteDestDialog.candidateDirs = candidates
            pasteDestDialog.isCutOp = isCut
            pasteDestDialog.itemCount = fileCount
            pasteDestDialog.open()
        }
    }

    FolderDialog {
        id: folderDialog
        title: "Open Photo Folder"
        currentFolder: "file://" + appController.rootPath
        onAccepted: {
            const folderStr = selectedFolder.toString()
            rootWin.restoreCanvasFocus()
            Qt.callLater(function() {
                appController.openDirectory(folderStr)
            })
        }
        onRejected: rootWin.restoreCanvasFocus()
    }

    // ── Multi-Folder Paste Destination Dialog ────────────────────────────────
    Kirigami.Dialog {
        id: pasteDestDialog
        title: (isCutOp ? "Move " : "Paste ") + itemCount + (itemCount === 1 ? " item" : " items") + " — Choose Folder"
        preferredWidth: Kirigami.Units.gridUnit * 28
        standardButtons: Kirigami.Dialog.Cancel
        padding: Kirigami.Units.largeSpacing

        property var candidateDirs: []
        property bool isCutOp: false
        property int itemCount: 1

        ColumnLayout {
            spacing: Kirigami.Units.mediumSpacing

            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "Multiple folders are selected. Choose which folder to " + (pasteDestDialog.isCutOp ? "move" : "paste") + " into:"
            }

            Repeater {
                model: pasteDestDialog.candidateDirs

                delegate: QQC2.ItemDelegate {
                    required property string modelData
                    Layout.fillWidth: true
                    icon.name: "folder"
                    text: modelData
                    onClicked: {
                        const dest = modelData
                        pasteDestDialog.close()
                        Qt.callLater(function() {
                            appController.pasteFilesInto(dest)
                        })
                    }
                }
            }

            Kirigami.Separator {
                visible: !pasteDestDialog.isCutOp && pasteDestDialog.candidateDirs.length > 1
                Layout.fillWidth: true
            }

            QQC2.Button {
                visible: !pasteDestDialog.isCutOp && pasteDestDialog.candidateDirs.length > 1
                Layout.fillWidth: true
                icon.name: "edit-paste"
                text: "Copy into all " + pasteDestDialog.candidateDirs.length + " selected folders"
                onClicked: {
                    const allDirs = pasteDestDialog.candidateDirs
                    pasteDestDialog.close()
                    Qt.callLater(function() {
                        appController.pasteFilesIntoAll(allDirs)
                    })
                }
            }
        }
    }

    ShortcutsWindow {
        id: shortcutsWindow
        transientParent: rootWin
    }

    // ── Settings Dialog ──────────────────────────────────────────────────────
    Kirigami.Dialog {
        id: settingsDialog
        title: "Settings"
        preferredWidth: Kirigami.Units.gridUnit * 32
        standardButtons: Kirigami.Dialog.Close
        padding: Kirigami.Units.largeSpacing

        ColumnLayout {
            spacing: Kirigami.Units.mediumSpacing

            Kirigami.Heading {
                level: 3
                text: "Selection Notifications"
            }

            QQC2.CheckBox {
                Layout.fillWidth: true
                text: "Show restore banner when multi-selection is cleared by arrow keys"
                checked: appController.showClearSelectionBanner
                onToggled: appController.setShowClearSelectionBanner(checked)
            }

            Kirigami.Separator { Layout.fillWidth: true }

            QQC2.Button {
                icon.name: "configure-shortcuts"
                text: "Configure Keyboard Shortcuts…"
                onClicked: {
                    settingsDialog.close()
                    appController.configureShortcuts()
                }
            }
        }
    }

    // Separate Overview & Viewer action lists for zero ActionToolBar warnings
    property list<Kirigami.Action> overviewActions: [
        Kirigami.Action {
            icon.name: "view-sidetree"
            text: "Folders"
            tooltip: rootWin.sc("Toggle / Focus Left File Tree Sidebar", "toggle_tree")
            checkable: true
            checked: appController.treeVisible
            onTriggered: appController.toggleFileTreeFocus()
        },
        Kirigami.Action {
            icon.name: "go-previous"
            text: "Back"
            tooltip: rootWin.sc("Back in Folder History", "go_back")
            enabled: appController.canGoBack
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: Qt.callLater(function() { appController.goBack() })
        },
        Kirigami.Action {
            icon.name: "go-next"
            text: "Forward"
            tooltip: rootWin.sc("Forward in Folder History", "go_forward")
            enabled: appController.canGoForward
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: Qt.callLater(function() { appController.goForward() })
        },
        Kirigami.Action {
            icon.name: "go-up"
            text: "Up"
            tooltip: rootWin.sc("Go Up to Parent Directory", "go_up")
            enabled: appController.canGoUp
            onTriggered: Qt.callLater(function() { appController.goUpDirectory() })
        },
        Kirigami.Action {
            icon.name: "folder-open"
            text: "Open…"
            tooltip: rootWin.sc("Open Folder", "open_folder")
            onTriggered: folderDialog.open()
        },
        Kirigami.Action {
            separator: true
        },
        Kirigami.Action {
            icon.name: "view-list-tree"
            text: "ls -R"
            tooltip: rootWin.sc("Toggle Recursive Child Folder Overview", "toggle_recursive")
            checkable: true
            checked: appController.recursive
            onTriggered: Qt.callLater(function() { appController.toggleRecursive() })
        },
        Kirigami.Action {
            icon.name: "view-preview"
            text: "View Photo"
            tooltip: rootWin.sc("Open Selected Photo", "view_photo")
            enabled: appController.currentIndex >= 0
            onTriggered: Qt.callLater(function() { appController.openSelectedPhoto() })
        }
    ]

    property list<Kirigami.Action> viewerActions: [
        Kirigami.Action {
            icon.name: "go-up"
            text: "Up"
            tooltip: rootWin.sc("Go Up to Parent Directory", "go_up")
            enabled: appController.canGoUp
            onTriggered: Qt.callLater(function() { appController.goUpDirectory() })
        },
        Kirigami.Action {
            icon.name: "view-grid"
            text: "Overview"
            tooltip: rootWin.sc("Return to Recursive ls-R Overview", "close_viewer")
            onTriggered: Qt.callLater(function() { appController.closeViewer() })
        },
        Kirigami.Action {
            separator: true
        },
        Kirigami.Action {
            icon.name: "arrow-left"
            text: "Prev"
            tooltip: rootWin.sc("Previous Photo — Keeps Zoom", "prev_photo")
            enabled: appController.currentIndex > 0
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: appController.moveLeft(0)
        },
        Kirigami.Action {
            icon.name: "arrow-right"
            text: "Next"
            tooltip: rootWin.sc("Next Photo — Keeps Zoom", "next_photo")
            enabled: appController.currentIndex >= 0 && appController.currentIndex < appController.totalPhotos - 1
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: appController.moveRight(0)
        },
        Kirigami.Action {
            icon.name: "zoom-out"
            text: "Zoom Out"
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: viewerPage.zoomAroundPoint(1.0 / 1.25, viewerPage.width * 0.5, viewerPage.height * 0.5)
        },
        Kirigami.Action {
            icon.name: "zoom-fit-best"
            text: "Fit"
            tooltip: rootWin.sc("Fit to Window", "zoom_fit")
            checkable: true
            checked: appController.zoomMode === "fit"
            onTriggered: appController.resetZoomToFit()
        },
        Kirigami.Action {
            icon.name: "zoom-original"
            text: "100%"
            tooltip: rootWin.sc("Persistent 1:1 Native Pixels", "zoom_100")
            checkable: true
            checked: appController.zoomMode === "explicit" && Math.abs(appController.zoomFactor - 1.0) < 0.01
            onTriggered: appController.setExplicitZoom(1.0)
        },
        Kirigami.Action {
            text: "200%"
            tooltip: rootWin.sc("Persistent 200% Zoom Across Photos", "zoom_200")
            checkable: true
            checked: appController.zoomMode === "explicit" && Math.abs(appController.zoomFactor - 2.0) < 0.01
            onTriggered: appController.setExplicitZoom(2.0)
        },
        Kirigami.Action {
            text: "800%"
            tooltip: rootWin.sc("Persistent 800% Pixel-Level Zoom", "zoom_800")
            checkable: true
            checked: appController.zoomMode === "explicit" && Math.abs(appController.zoomFactor - 8.0) < 0.01
            onTriggered: appController.setExplicitZoom(8.0)
        },
        Kirigami.Action {
            icon.name: "zoom-in"
            text: "Zoom In"
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: viewerPage.zoomAroundPoint(1.25, viewerPage.width * 0.5, viewerPage.height * 0.5)
        },
        Kirigami.Action {
            icon.name: "view-grid-symbolic"
            text: "Pixel Grid"
            tooltip: rootWin.sc("Toggle 1px Pixel Grid at ≥600% Zoom", "pixel_grid")
            checkable: true
            checked: appController.showPixelGrid
            onTriggered: appController.togglePixelGrid()
        }
    ]

    // ── Keyboard Navigation Overlays ─────────────────────────────────────────
    // Tab focus ring: lives inside the focused item, so it follows it around
    Rectangle {
        parent: keyNav ? keyNav.focusItem : null
        visible: parent !== null
        anchors.fill: parent
        z: 1000
        color: "transparent"
        radius: Kirigami.Units.cornerRadius
        border.width: 2
        border.color: Kirigami.Theme.highlightColor
    }

    // While Alt is held, each icon-only button shows its accelerator letter
    Item {
        parent: rootWin.QQC2.Overlay.overlay
        anchors.fill: parent
        z: 1000

        Repeater {
            model: keyNav ? keyNav.accelerators : []

            delegate: Kirigami.ShadowedRectangle {
                id: badge
                required property var modelData

                Kirigami.Theme.colorSet: Kirigami.Theme.Tooltip
                Kirigami.Theme.inherit: false

                height: letter.implicitHeight
                width: Math.max(height, letter.implicitWidth + Kirigami.Units.smallSpacing * 2)
                x: Math.max(0, Math.min(parent.width - width, modelData.x - width / 2))
                y: Math.min(parent.height - height, modelData.y - height / 2)
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.backgroundColor
                border.width: 1
                border.color: Kirigami.Theme.highlightColor
                shadow.size: Kirigami.Units.smallSpacing
                shadow.color: Qt.rgba(0, 0, 0, 0.25)

                QQC2.Label {
                    id: letter
                    anchors.centerIn: parent
                    text: badge.modelData.letter
                    font: Kirigami.Theme.smallFont
                }
            }
        }
    }

    // Characters used by Alt shortcuts are claimed up front, so that Kirigami
    // never assigns them to a button.
    Item {
        Repeater {
            model: appController.reservedAccelerators

            delegate: Item {
                required property string modelData
                Kirigami.MnemonicData.enabled: true
                Kirigami.MnemonicData.controlType: Kirigami.MnemonicData.DialogButton
                Kirigami.MnemonicData.label: "&" + modelData
            }
        }
    }

    // ── Application Menu (Alt+M) ─────────────────────────────────────────────
    AppMenu {
        id: appMenu
        onClosed: if (appController.viewMode.length > 0) canvasStage.forceActiveFocus()

        ActionItem { command: "open_folder" }

        AppMenu {
            title: "&View"
            ActionItem { command: "toggle_tree"; checkable: true; checked: appController.treeVisible }
            ActionItem { command: "toggle_tree_top"; checkable: true; checked: appController.treeTopIsFsRoot }
            ActionItem { command: "toggle_recursive"; checkable: true; checked: appController.recursive }
            ActionItem { command: "toggle_empty"; checkable: true; checked: appController.showEmptyFolders }
            ActionItem { command: "show_hidden"; checkable: true; checked: appController.showHidden }
            QQC2.MenuSeparator {}
            ActionItem { command: "zoom_view_reset" }
            ActionItem { command: "resize_mode" }
            ActionItem { command: "fullscreen" }
        }
        AppMenu {
            title: "&Selection"
            ActionItem { command: "select_all" }
            ActionItem { command: "deselect_all" }
            ActionItem { command: "invert_selection" }
            ActionItem { command: "restore_selection" }
            ActionItem { command: "redo_selection" }
            QQC2.MenuSeparator {}
            QQC2.MenuItem {
                text: "Drag Selection Includes Folders"
                checkable: true
                checked: appController.dragIncludesFolders
                onTriggered: appController.toggleDragIncludesFolders()
            }
            ActionItem { command: "aggregate_recursive" }
            ActionItem { command: "aggregate_direct" }
        }
        AppMenu {
            title: "F&older"
            ActionItem { command: "go_up" }
            ActionItem { command: "collapse_folder" }
            ActionItem { command: "flatten_folder" }
            ActionItem { command: "refresh" }
            QQC2.MenuSeparator {}
            ActionItem { command: "new_folder" }
            ActionItem { command: "undo_file" }
        }

        QQC2.MenuSeparator {}
        ActionItem { command: "configure_shortcuts" }
        ActionItem { command: "settings" }
        ActionItem { command: "quit" }
    }

    // Pane resize mode (Alt+%)
    property bool animate: true
    readonly property bool resizeMode: paneResizer.active

    function paneKey(code, modifiers) {
        paneResizer.key(code, modifiers)
    }

    // ── Main Kirigami Page (Left File Tree + Overview / Viewer) ──────────────
    pageStack.initialPage: Kirigami.Page {
        id: mainPage
        padding: 0
        title: appController.viewMode === "viewer" && appController.currentFileName.length > 0
               ? appController.currentFileName
               : appController.rootName

        actions: appController.viewMode === "viewer"
                 ? rootWin.viewerActions
                 : rootWin.overviewActions

        // ── Dolphin-style Location Breadcrumbs & Search Sub-Header ───────────
        header: Rectangle {
            readonly property bool navContainer: true
            Kirigami.Theme.colorSet: Kirigami.Theme.Header
            Kirigami.Theme.inherit: false
            color: Kirigami.Theme.backgroundColor
            id: locationBar
            readonly property real naturalHeight: subHeaderRow.implicitHeight + Kirigami.Units.smallSpacing * 2 + 1
            implicitHeight: mainPage.shownTop
            clip: true

            RowLayout {
                id: subHeaderRow
                x: Kirigami.Units.largeSpacing
                width: locationBar.width - Kirigami.Units.largeSpacing * 2
                height: implicitHeight
                y: Math.round((locationBar.height - height) / 2)
                spacing: Kirigami.Units.mediumSpacing

                QQC2.ToolButton {
                    id: menuButton
                    property string accelerator: "m"
                    focusPolicy: Qt.NoFocus
                    icon.name: "application-menu"
                    text: "Menu"
                    display: QQC2.AbstractButton.IconOnly
                    checked: appMenu.visible
                    QQC2.ToolTip.visible: (hovered || visualFocus) && !appMenu.visible
                    QQC2.ToolTip.text: rootWin.sc("Application Menu", "open_menu")
                    onClicked: mainPage.openAppMenu()
                }

                Flickable {
                    visible: !rootWin.editingPath
                    Layout.fillWidth: true
                    implicitHeight: 30
                    contentWidth: crumbRow.implicitWidth
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    id: crumbFlick

                    // Clicking the empty part of the trail edits the location
                    MouseArea {
                        width: crumbFlick.width
                        height: crumbFlick.height
                        x: crumbFlick.contentX
                        cursorShape: Qt.IBeamCursor
                        onClicked: appController.triggerAction("edit_location")
                    }

                    // Keep the prime folder in sight, or the folder Alt+Up points at
                    function reveal() {
                        let x = contentWidth
                        for (let i = 0; i < crumbRow.children.length; i++) {
                            const crumb = crumbRow.children[i]
                            if (crumb.modelData !== undefined && crumb.modelData.path === appController.pendingPath)
                                x = crumb.x + crumb.width
                        }
                        contentX = Math.max(0, Math.min(contentWidth - width, x - width))
                    }
                    onContentWidthChanged: Qt.callLater(reveal)
                    onWidthChanged: Qt.callLater(reveal)
                    Connections {
                        target: appController
                        function onPendingPathChanged() { Qt.callLater(crumbFlick.reveal) }
                    }

                    Row {
                        id: crumbRow
                        height: parent.height
                        spacing: 2

                        Repeater {
                            model: appController.breadcrumbs

                            delegate: Row {
                                required property var modelData
                                required property int index
                                height: crumbRow.height
                                spacing: 2

                                Kirigami.Icon {
                                    visible: index > 0
                                    anchors.verticalCenter: parent.verticalCenter
                                    source: "arrow-right"
                                    width: Kirigami.Units.iconSizes.small
                                    height: Kirigami.Units.iconSizes.small
                                    opacity: 0.6
                                }

                                QQC2.ToolButton {
                                    focusPolicy: Qt.NoFocus
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.label === "/" ? "Root" : modelData.label
                                    icon.name: modelData.label === "/" ? "drive-harddisk" : ""
                                    font.bold: index === appController.breadcrumbs.length - 1
                                    // Alt+Up points here; Enter makes it the prime folder
                                    readonly property bool navCursor: appController.pendingPath === modelData.path
                                    readonly property bool isCrumb: true

                                    Rectangle {
                                        anchors.fill: parent
                                        visible: parent.navCursor || rootWin.dropPath === modelData.path
                                        radius: Kirigami.Units.cornerRadius
                                        color: Qt.alpha(Kirigami.Theme.highlightColor, 0.3)
                                        border.width: 2
                                        border.color: Kirigami.Theme.highlightColor
                                    }
                                    onClicked: {
                                        const targetPath = modelData.path
                                        Qt.callLater(function() {
                                            appController.openDirectory(targetPath)
                                        })
                                    }
                                }
                            }
                        }
                    }
                }

                LocationField {
                    id: pathTextField
                    objectName: "pathTextField"
                    visible: rootWin.editingPath
                    Layout.fillWidth: true
                    onChosen: function(location) {
                        rootWin.restoreCanvasFocus()
                        Qt.callLater(function() {
                            appController.openDirectory(location)
                        })
                    }
                    onCancelled: rootWin.restoreCanvasFocus()
                }

                QQC2.ToolButton {
                    visible: rootWin.editingPath
                    focusPolicy: Qt.NoFocus
                    icon.name: "document-open-recent"
                    text: "Recent Locations"
                    display: QQC2.AbstractButton.IconOnly
                    QQC2.ToolTip.visible: hovered || visualFocus
                    QQC2.ToolTip.text: "Recent Locations (Down)"
                    onClicked: pathTextField.showHistory()
                }

                QQC2.ToolButton {
                    focusPolicy: Qt.NoFocus
                    icon.name: rootWin.editingPath ? "dialog-ok-apply" : "edit-entry"
                    text: rootWin.editingPath ? "Open Location" : "Edit Location"
                    display: QQC2.AbstractButton.IconOnly
                    QQC2.ToolTip.visible: hovered || visualFocus
                    QQC2.ToolTip.text: rootWin.sc("Edit Location", "edit_location")
                    onClicked: {
                        if (rootWin.editingPath) {
                            const targetPath = pathTextField.text
                            rootWin.restoreCanvasFocus()
                            Qt.callLater(function() {
                                appController.openDirectory(targetPath)
                            })
                        } else {
                            pathTextField.text = appController.rootPath
                            rootWin.editingPath = true
                            pathTextField.forceActiveFocus()
                            pathTextField.selectAll()
                        }
                    }
                }

                Kirigami.SearchField {
                    id: searchField
                    visible: appController.viewMode === "overview"
                    Layout.preferredWidth: 200
                    placeholderText: "Filter photos…"
                    delaySearch: false
                    onTextChanged: {
                        if (text !== appController.searchQuery) {
                            appController.setSearchQuery(text)
                        }
                    }
                    Keys.onEscapePressed: {
                        if (text.length > 0) {
                            text = ""
                        }
                        rootWin.restoreCanvasFocus()
                    }
                    Keys.onReturnPressed: rootWin.restoreCanvasFocus()
                }

                // Zoom of the whole view, and next to it the extra factor for images
                RowLayout {
                    visible: appController.viewMode === "overview"
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Icon {
                        source: "zoom"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }
                    QQC2.Slider {
                        id: zoomSlider
                        focusPolicy: Qt.NoFocus
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 5
                        from: 0.6
                        to: 2.5
                        Accessible.name: "View zoom"
                        QQC2.ToolTip.visible: hovered || visualFocus
                        QQC2.ToolTip.text: rootWin.sc("Zoom of text, folders and images", "zoom_view_in")
                        onMoved: overviewPage.zoom = value
                        onPressedChanged: {
                            if (pressed)
                                overviewPage.startGesture(overviewPage.height / 2)
                            else
                                overviewPage.finishZoom()
                        }
                        Binding on value {
                            when: !zoomSlider.pressed
                            value: overviewPage.zoom
                            restoreMode: Binding.RestoreNone
                        }
                    }
                    QQC2.Label {
                        text: Math.round(overviewPage.zoom * 100) + "%"
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 2.2
                    }

                    Kirigami.Icon {
                        source: "image-x-generic"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }
                    QQC2.Slider {
                        id: imageSlider
                        focusPolicy: Qt.NoFocus
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 5
                        from: Math.log(0.1)
                        to: Math.log(5)
                        Accessible.name: "Image size factor"
                        QQC2.ToolTip.visible: hovered || visualFocus
                        QQC2.ToolTip.text: rootWin.sc("Extra size factor for images only", "zoom_in")
                        onMoved: overviewPage.imageFactor = Math.exp(value)
                        onPressedChanged: {
                            if (pressed)
                                overviewPage.startGesture(overviewPage.height / 2)
                            else
                                overviewPage.finishImageZoom()
                        }
                        Binding on value {
                            when: !imageSlider.pressed
                            value: Math.log(overviewPage.imageFactor)
                            restoreMode: Binding.RestoreNone
                        }
                    }
                    QQC2.Label {
                        text: "×" + overviewPage.imageFactor.toFixed(2)
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 2.4
                    }
                }
            }

            Kirigami.Separator {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
            }
        }

        // ── Main Content: Resizable Folders Panel + Overview / Viewer ────────
        // Pane sizes, in whole pixels
        readonly property int shownTree: Math.round(paneResizer.treeWidth)
        readonly property int shownMap: Math.round(paneResizer.mapWidth)
        readonly property int shownTop: Math.round(paneResizer.topHeight)
        readonly property int shownBottom: Math.round(paneResizer.bottomHeight)

        function focusedPane() {
            if (appController.treeFocused)
                return "tree"
            if (appController.pendingPath.length > 0)
                return "location"
            const widget = (keyNav ? keyNav.focusItem : null) || rootWin.activeFocusItem
            for (let item = widget; item; item = item.parent) {
                if (item === locationBar)
                    return "location"
                if (item === statusBar)
                    return "status"
                if (item === fileTreeSidebar)
                    return "tree"
                if (item === overviewPage.minimapItem)
                    return "map"
            }
            return "main"
        }

        function openAppMenu() {
            appMenu.popup(menuButton, 0, menuButton.height)
            appMenu.currentIndex = 0
            appMenu.forceActiveFocus()
        }

        PaneResizer {
            id: paneResizer
            panes: ({ location: locationBar, tree: fileTreeSidebar, main: mainViews,
                      map: overviewPage.minimapItem, status: statusBar })
            treeShown: appController.treeVisible
            mapShown: appController.viewMode === "overview"
            rowWidth: canvasStage.width
            columnHeight: canvasStage.height + locationBar.height + statusBar.height
            naturalTop: locationBar.naturalHeight
            naturalBottom: statusBar.naturalHeight
            focusedPane: mainPage.focusedPane
        }

        Item {
            id: canvasStage
            objectName: "canvasStage"
            anchors.fill: parent
            focus: true

            // ── Dolphin-style Folders Panel (Alt+F1 3-state) ─────────────────
            Rectangle {
                id: fileTreeSidebar
                objectName: "fileTreeSidebar"
                readonly property bool navContainer: true
                // Eases between zoom steps; follows the fingers during a pinch
                property real pinchZoom: 0
                property real zoom: pinchZoom > 0 ? pinchZoom : appController.treeZoom
                Behavior on zoom {
                    enabled: !treePinch.active
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }
                visible: appController.treeVisible
                height: parent.height
                width: visible ? Math.min(mainPage.shownTree, parent.width - 220) : 0
                Kirigami.Theme.colorSet: Kirigami.Theme.View
                Kirigami.Theme.inherit: false
                color: Kirigami.Theme.backgroundColor

                PinchHandler {
                    id: treePinch
                    target: null
                    property real startZoom: 1
                    onActiveChanged: {
                        if (active) {
                            startZoom = fileTreeSidebar.zoom
                        } else if (fileTreeSidebar.pinchZoom > 0) {
                            appController.setViewZoom(true, overviewPage.nearestZoom(
                                                                                 fileTreeSidebar.pinchZoom))
                            fileTreeSidebar.pinchZoom = 0
                        }
                    }
                    onActiveScaleChanged: {
                        if (active)
                            fileTreeSidebar.pinchZoom = Math.max(0.6, Math.min(2.5, startZoom * activeScale))
                    }
                }

                AppMenu {
                    id: treeMenu
                    onVisibleChanged: rootWin.treeMenuOpen = visible
                    QQC2.MenuItem {
                        text: "Open as Prime Folder"
                        icon.name: "folder-open"
                        onTriggered: {
                            const p = appController.treeCurrentFolder()
                            appController.setTreeFocused(false)
                            Qt.callLater(function() { appController.openDirectory(p) })
                        }
                    }
                    QQC2.MenuSeparator {}
                    ActionItem { command: "tree_copy" }
                    ActionItem { command: "tree_cut" }
                    ActionItem { command: "tree_paste" }
                    QQC2.MenuSeparator {}
                    ActionItem { command: "new_folder" }
                    ActionItem { command: "rename" }
                    ActionItem { command: "move_to_trash" }
                    ActionItem { command: "delete" }
                    QQC2.MenuSeparator {}
                    ActionItem { command: "open_with" }
                    ActionItem { command: "show_in_file_manager" }
                    ActionItem { command: "properties" }
                }



                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    QQC2.ToolBar {
                        Layout.fillWidth: true

                        RowLayout {
                            anchors.fill: parent
                            spacing: Kirigami.Units.smallSpacing

                            Kirigami.Heading {
                                level: 4
                                text: "Folders"
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.leftMargin: Kirigami.Units.smallSpacing
                            }

                            QQC2.ToolButton {
                                focusPolicy: Qt.NoFocus
                                text: "Close Panel"
                                display: QQC2.AbstractButton.IconOnly
                                icon.name: "window-close"
                                QQC2.ToolTip.visible: hovered || visualFocus
                                QQC2.ToolTip.text: rootWin.sc("Close Panel", "toggle_tree")
                                onClicked: appController.setTreeVisible(false)
                            }
                        }
                    }

                    Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    QQC2.ScrollView {
                        anchors.fill: parent

                        ListView {
                            id: treeListView
                            objectName: "treeListView"
                            readonly property bool navList: true
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            model: appController.treeModel
                            currentIndex: -1

                            function revealCurrent() {
                                const row = appController.treeCurrentIndex
                                if (visible && row >= 0 && row < count) {
                                    forceLayout()
                                    const from = contentY
                                    positionViewAtIndex(row, ListView.Contain)
                                    const to = contentY
                                    contentY = from
                                    revealScroll.stop()
                                    revealScroll.to = to
                                    revealScroll.start()
                                }
                            }

                            NumberAnimation {
                                id: revealScroll
                                target: treeListView
                                property: "contentY"
                                duration: rootWin.animate ? Kirigami.Units.longDuration : 0
                                easing.type: Easing.OutCubic
                            }

                            onVisibleChanged: Qt.callLater(revealCurrent)
                            Component.onCompleted: Qt.callLater(revealCurrent)

                            Connections {
                                target: appController
                                function onTreeRevealRequested(row) {
                                    Qt.callLater(treeListView.revealCurrent)
                                }
                            }

                            function openContextMenu() {
                                const item = itemAtIndex(appController.treeCurrentIndex)
                                if (item)
                                    treeMenu.popup(item, item.width / 2, item.height)
                            }

                            delegate: QQC2.ItemDelegate {
                                id: treeRow
                                required property int index
                                required property string name
                                required property string path
                                required property int depth
                                required property bool hasChildren
                                required property bool isExpanded
                                required property int photoCount
                                required property bool isLocation

                                width: ListView.view.width
                                focusPolicy: Qt.NoFocus
                                highlighted: index === appController.treeCurrentIndex
                                // Full strength only while the panel has the keyboard
                                opacity: highlighted && !appController.treeFocused ? 0.6 : 1.0
                                readonly property real zoom: fileTreeSidebar.zoom
                                readonly property real iconSize: Kirigami.Units.iconSizes.small * zoom
                                font.pointSize: Kirigami.Theme.defaultFont.pointSize * zoom
                                leftPadding: Kirigami.Units.smallSpacing + depth * Kirigami.Units.gridUnit * zoom

                                readonly property color textColor: highlighted || down
                                                                   ? Kirigami.Theme.highlightedTextColor
                                                                   : Kirigami.Theme.textColor

                                onClicked: {
                                    appController.setTreeFocused(true)
                                    canvasStage.forceActiveFocus()
                                    const r = index
                                    Qt.callLater(function() { appController.treeClickRow(r) })
                                }
                                // Entering an entry hands the keyboard to that folder in the
                                // main view (the chevron and Left / Right expand)
                                onDoubleClicked: {
                                    const r = index
                                    Qt.callLater(function() { appController.treeActivateRow(r) })
                                }

                                TapHandler {
                                    acceptedButtons: Qt.RightButton
                                    onTapped: {
                                        appController.setTreeFocused(true)
                                        appController.treeSelectRow(treeRow.index)
                                        treeMenu.popup()
                                    }
                                }

                                contentItem: RowLayout {
                                    spacing: Kirigami.Units.smallSpacing

                                    // Marks the folder a drag would drop into
                                    Rectangle {
                                        parent: treeRow
                                        anchors.fill: parent
                                        visible: rootWin.dropPath === treeRow.path
                                        color: Qt.alpha(Kirigami.Theme.highlightColor, 0.25)
                                        border.width: 2
                                        border.color: Kirigami.Theme.highlightColor
                                        radius: Kirigami.Units.cornerRadius
                                    }

                                    Item {
                                        Layout.preferredWidth: treeRow.iconSize
                                        Layout.preferredHeight: treeRow.iconSize

                                        Kirigami.Icon {
                                            anchors.fill: parent
                                            visible: treeRow.hasChildren
                                            source: treeRow.isExpanded ? "arrow-down" : "arrow-right"
                                            color: treeRow.textColor
                                            isMask: true
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            enabled: treeRow.hasChildren
                                            onClicked: {
                                                appController.setTreeFocused(true)
                                                canvasStage.forceActiveFocus()
                                                const r = treeRow.index
                                                Qt.callLater(function() { appController.treeToggleExpand(r) })
                                            }
                                        }
                                    }

                                    Kirigami.Icon {
                                        source: treeRow.path === "/" ? "folder-root"
                                                : (treeRow.isExpanded ? "folder-open" : "folder")
                                        Layout.preferredWidth: treeRow.iconSize
                                        Layout.preferredHeight: treeRow.iconSize
                                    }

                                    QQC2.Label {
                                        text: treeRow.name.length > 0 ? treeRow.name : "/"
                                        elide: Text.ElideRight
                                        font.bold: treeRow.isLocation
                                        font.pointSize: treeRow.font.pointSize
                                        color: treeRow.textColor
                                        Layout.fillWidth: true
                                    }



                                    QQC2.Label {
                                        visible: treeRow.photoCount > 0
                                        text: treeRow.photoCount
                                        font.pointSize: Kirigami.Theme.smallFont.pointSize * treeRow.zoom
                                        color: treeRow.textColor
                                        opacity: 0.6
                                    }
                                }
                            }
                        }
                    }

                    KineticArea {
                        target: treeListView
                        onZoomRequested: function(steps) { appController.zoomView(true, steps) }
                    }
                    }
                }
            }

            Kirigami.Separator {
                id: treeDivider
                visible: appController.treeVisible
                x: fileTreeSidebar.width
                width: visible ? implicitWidth : 0
                height: parent.height
            }

            PaneHandle {
                resizer: paneResizer
                divider: "tree"
                visible: appController.treeVisible
                x: treeDivider.x - width / 2
                width: grip
                height: parent.height
            }
            PaneHandle {
                resizer: paneResizer
                divider: "map"
                visible: appController.viewMode === "overview"
                x: parent.width - overviewPage.minimapItem.width - width / 2
                width: grip
                height: parent.height
            }
            PaneHandle {
                resizer: paneResizer
                divider: "top"
                width: parent.width
                height: grip / 2 + 1
            }
            PaneHandle {
                resizer: paneResizer
                divider: "bottom"
                y: parent.height - height
                width: parent.width
                height: grip / 2 + 1
            }

            // ── Right Main Pane: Overview + Pixel-Exact Viewer ───────────────
            Item {
                id: mainViews
                x: fileTreeSidebar.width + treeDivider.width
                width: parent.width - x
                height: parent.height

                OverviewPage {
                    id: overviewPage
                    anchors.fill: parent
                    minimapWidth: mainPage.shownMap
                    visible: appController.viewMode === "overview"
                    dropPath: rootWin.dropPath
                }

                PhotoViewerPage {
                    id: viewerPage
                    anchors.fill: parent
                    visible: appController.viewMode === "viewer"
                }
            }
        }

        function openContextMenu() {
            if (appController.treeFocused)
                treeListView.openContextMenu()
            else if (appController.viewMode === "viewer")
                viewerPage.openContextMenu()
            else
                overviewPage.openContextMenu()
        }

        // Where a drag may be dropped: tree entries, breadcrumbs and the overview
        Component.onCompleted: rootWin.dropAreas = function(x, y) {
            if (fileTreeSidebar.visible) {
                const p = treeListView.mapFromItem(null, x, y)
                if (p.x >= 0 && p.y >= 0 && p.x <= treeListView.width && p.y <= treeListView.height) {
                    const item = treeListView.itemAt(p.x + treeListView.contentX, p.y + treeListView.contentY)
                    return item ? item.path : ""
                }
            }
            const c = crumbRow.mapFromItem(null, x, y)
            if (crumbRow.visible && c.y >= 0 && c.y <= crumbRow.height) {
                const crumb = crumbRow.childAt(c.x, c.y)
                if (crumb && crumb.modelData !== undefined)
                    return crumb.modelData.path
            }
            if (appController.viewMode !== "overview")
                return ""
            const o = overviewPage.mapFromItem(null, x, y)
            return overviewPage.dropTargetAt(o.x, o.y)
        }

        // ── Kirigami Theme-Aware Status Footer ───────────────────────────────
        footer: Rectangle {
            id: statusBar
            Kirigami.Theme.colorSet: Kirigami.Theme.Window
            Kirigami.Theme.inherit: false
            color: Kirigami.Theme.backgroundColor
            readonly property real naturalHeight: statusRow.implicitHeight + Kirigami.Units.smallSpacing * 2 + 1
            implicitHeight: mainPage.shownBottom
            clip: true

            Kirigami.Separator {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
            }

            RowLayout {
                id: statusRow
                x: Kirigami.Units.largeSpacing
                width: statusBar.width - Kirigami.Units.largeSpacing * 2
                height: implicitHeight
                y: Math.round((statusBar.height - height) / 2)
                spacing: Kirigami.Units.largeSpacing

                // Mode indicator, as in modal editors
                QQC2.Label {
                    visible: rootWin.resizeMode
                    text: "RESIZE " + (paneResizer.titles[paneResizer.current] ?? "")
                          + ": arrows or drag · Tab / Alt+arrows choose · Esc done"
                    font.bold: true
                    color: Kirigami.Theme.highlightColor
                }

                StatusText {
                    text: {
                        let pos = appController.totalPhotos > 0
                                  ? (appController.currentIndex + 1) + " / " + appController.totalPhotos
                                  : "0 photos"
                        if (appController.selectedCount > 1)
                            return pos + " (" + appController.selectedCount + " selected)"
                        return pos
                    }
                    font.family: "monospace"
                    font.bold: true
                    color: Kirigami.Theme.highlightColor
                }

                // Buffering bar while any folder is still being listed
                // Always there, greyed out when idle, so the text beside it never moves
                QQC2.ProgressBar {
                    enabled: appController.loading
                    indeterminate: appController.loading
                    value: 0
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 7
                }

                StatusText {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0 // take only what the others leave
                    font.family: "monospace"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    text: {
                        if (appController.pendingPath.length > 0)
                            return appController.pendingPath + "  (Left/Right to move, Enter to open, Esc to cancel)"
                        if (appController.cursorFolderPath.length > 0 && appController.cursorPhotoIndex < 0)
                            return appController.cursorFolderPath + "  (folder)"
                        if (appController.currentIndex < 0)
                            return appController.rootPath
                        let rel = appController.currentRelFolder === "."
                                  ? "./" + appController.currentFileName
                                  : appController.currentRelFolder + "/" + appController.currentFileName
                        let dims = (appController.currentImageWidth > 0 && appController.currentImageHeight > 0)
                                   ? "  •  " + appController.currentImageWidth + "×" + appController.currentImageHeight + " px"
                                   : ""
                        let sz = appController.currentFileSizeText.length > 0
                                 ? "  •  " + appController.currentFileSizeText
                                 : ""
                        return rel + dims + sz
                    }
                }

                StatusText {
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    color: Kirigami.Theme.disabledTextColor
                    text: appController.viewMode === "overview"
                          ? [rootWin.sc("Folders", "toggle_tree"), "Alt: Accelerators",
                             "Drag/Shift+Arrows: Select"].join(" • ")
                          : [rootWin.sc("Zoom Fit", "zoom_fit"), rootWin.sc("Overview", "close_viewer"),
                             "Wheel: Zoom"].join(" • ")
                }
            }
        }
    }
}
