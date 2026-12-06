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
        if (AppController.viewMode === "viewer" && AppController.currentFileName.length > 0) {
            let zLabel = AppController.zoomMode === "explicit"
                         ? viewerPage.effectivePercent + "% Locked"
                         : "Fit " + viewerPage.effectivePercent + "%"
            return AppController.currentFileName + " [" + zLabel + "] — " + AppController.rootName
        }
        return AppController.rootName + " (" + AppController.totalPhotos + " photos) — M3ga Panopticon"
    }

    property bool editingPath: false
    readonly property bool modalOpen: settingsDialog.visible
                                      || pasteDestDialog.visible
                                      || appMenu.visible
                                      || filterModeMenu.visible
                                      || filterHelpMenu.visible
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
        const keys = AppController.shortcutRevision >= 0 ? AppController.shortcutLabel(name) : ""
        return keys.length > 0 ? label + " (" + keys + ")" : label
    }

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    pageStack.globalToolBar.showNavigationButtons: Kirigami.ApplicationHeaderStyle.NoNavigationButtons

    Connections {
        target: AppController
        function onOpenFolderDialogRequested() {
            folderDialog.open()
        }
        function onFocusPathBarRequested() {
            pathTextField.text = AppController.rootPath + "/"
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
        function onOpenAboutRequested() {
            aboutWindow.show()
            aboutWindow.raise()
            aboutWindow.requestActivate()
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
        currentFolder: "file://" + AppController.rootPath
        onAccepted: {
            const folderStr = selectedFolder.toString()
            rootWin.restoreCanvasFocus()
            Qt.callLater(function() {
                AppController.openDirectory(folderStr)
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
                            AppController.pasteFilesInto(dest)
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
                        AppController.pasteFilesIntoAll(allDirs)
                    })
                }
            }
        }
    }

    ShortcutsWindow {
        id: shortcutsWindow
        transientParent: rootWin
    }

    AboutWindow {
        id: aboutWindow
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
                checked: AppController.showClearSelectionBanner
                onToggled: AppController.setShowClearSelectionBanner(checked)
            }

            Kirigami.Separator { Layout.fillWidth: true }

            QQC2.Button {
                icon.name: "configure-shortcuts"
                text: "Configure Keyboard Shortcuts…"
                onClicked: {
                    settingsDialog.close()
                    AppController.configureShortcuts()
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
            checked: AppController.treeVisible
            onTriggered: AppController.toggleFileTreeFocus()
        },
        Kirigami.Action {
            icon.name: "view-list-icons"
            text: "Aggregates"
            tooltip: rootWin.sc("Toggle / Focus the Aggregates Panel", "toggle_aggregates")
            checkable: true
            checked: AppController.aggregatesVisible
            onTriggered: AppController.toggleAggregatesFocus()
        },
        Kirigami.Action {
            icon.name: "go-previous"
            text: "Back"
            tooltip: rootWin.sc("Back in Folder History", "go_back")
            enabled: AppController.canGoBack
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: Qt.callLater(function() { AppController.goBack() })
        },
        Kirigami.Action {
            icon.name: "go-next"
            text: "Forward"
            tooltip: rootWin.sc("Forward in Folder History", "go_forward")
            enabled: AppController.canGoForward
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: Qt.callLater(function() { AppController.goForward() })
        },
        Kirigami.Action {
            icon.name: "go-up"
            text: "Up"
            tooltip: rootWin.sc("Go Up to Parent Directory", "go_up")
            enabled: AppController.canGoUp
            onTriggered: Qt.callLater(function() { AppController.goUpDirectory() })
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
            checked: AppController.recursive
            onTriggered: Qt.callLater(function() { AppController.toggleRecursive() })
        },
        Kirigami.Action {
            icon.name: "view-preview"
            text: "View Photo"
            tooltip: rootWin.sc("Open Selected Photo", "view_photo")
            enabled: AppController.currentIndex >= 0
            onTriggered: Qt.callLater(function() { AppController.openSelectedPhoto() })
        }
    ]

    property list<Kirigami.Action> viewerActions: [
        Kirigami.Action {
            icon.name: "go-up"
            text: "Up"
            tooltip: rootWin.sc("Go Up to Parent Directory", "go_up")
            enabled: AppController.canGoUp
            onTriggered: Qt.callLater(function() { AppController.goUpDirectory() })
        },
        Kirigami.Action {
            icon.name: "view-grid"
            text: "Overview"
            tooltip: rootWin.sc("Return to Recursive ls-R Overview", "close_viewer")
            onTriggered: Qt.callLater(function() { AppController.closeViewer() })
        },
        Kirigami.Action {
            separator: true
        },
        Kirigami.Action {
            icon.name: "arrow-left"
            text: "Prev"
            tooltip: rootWin.sc("Previous Photo — Keeps Zoom", "prev_photo")
            enabled: AppController.currentIndex > 0
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: AppController.moveLeft(0)
        },
        Kirigami.Action {
            icon.name: "arrow-right"
            text: "Next"
            tooltip: rootWin.sc("Next Photo — Keeps Zoom", "next_photo")
            enabled: AppController.currentIndex >= 0 && AppController.currentIndex < AppController.totalPhotos - 1
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: AppController.moveRight(0)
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
            checked: AppController.zoomMode === "fit"
            onTriggered: AppController.resetZoomToFit()
        },
        Kirigami.Action {
            icon.name: "zoom-original"
            text: "100%"
            tooltip: rootWin.sc("Persistent 1:1 Native Pixels", "zoom_100")
            checkable: true
            checked: AppController.zoomMode === "explicit" && Math.abs(AppController.zoomFactor - 1.0) < 0.01
            onTriggered: AppController.setExplicitZoom(1.0)
        },
        Kirigami.Action {
            text: "200%"
            tooltip: rootWin.sc("Persistent 200% Zoom Across Photos", "zoom_200")
            checkable: true
            checked: AppController.zoomMode === "explicit" && Math.abs(AppController.zoomFactor - 2.0) < 0.01
            onTriggered: AppController.setExplicitZoom(2.0)
        },
        Kirigami.Action {
            text: "800%"
            tooltip: rootWin.sc("Persistent 800% Pixel-Level Zoom", "zoom_800")
            checkable: true
            checked: AppController.zoomMode === "explicit" && Math.abs(AppController.zoomFactor - 8.0) < 0.01
            onTriggered: AppController.setExplicitZoom(8.0)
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
            checked: AppController.showPixelGrid
            onTriggered: AppController.togglePixelGrid()
        }
    ]

    // ── Keyboard Navigation Overlays ─────────────────────────────────────────
    // Tab focus ring: lives inside the focused item, so it follows it around
    Rectangle {
        parent: KeyNav.focusItem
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
            model: KeyNav.accelerators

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
            model: AppController.reservedAccelerators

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
        onClosed: if (AppController.viewMode.length > 0) canvasStage.forceActiveFocus()

        ActionItem { command: "open_folder" }

        AppMenu {
            title: "&View"
            ActionItem { command: "toggle_tree"; checkable: true; checked: AppController.treeVisible }
            ActionItem { command: "toggle_aggregates"; checkable: true; checked: AppController.aggregatesVisible }
            ActionItem { command: "toggle_tree_top"; checkable: true; checked: AppController.treeTopIsFsRoot }
            ActionItem { command: "toggle_recursive"; checkable: true; checked: AppController.recursive }
            ActionItem { command: "toggle_empty"; checkable: true; checked: AppController.showEmptyFolders }
            ActionItem { command: "show_hidden"; checkable: true; checked: AppController.showHidden }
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
                checked: AppController.dragIncludesFolders
                onTriggered: AppController.toggleDragIncludesFolders()
            }
            ActionItem { command: "aggregate_recursive" }
            ActionItem { command: "aggregate_direct" }
        }
        AppMenu {
            title: "F&older"
            ActionItem { command: "go_up" }
            ActionItem { command: "collapse_folder" }
            ActionItem { command: "expand_selected" }
            ActionItem { command: "flatten_folder" }
            ActionItem { command: "refresh" }
            QQC2.MenuSeparator {}
            ActionItem { command: "new_folder" }
            ActionItem { command: "undo_file" }
        }

        QQC2.MenuSeparator {}
        ActionItem { command: "configure_shortcuts" }
        ActionItem { command: "settings" }
        ActionItem { command: "about" }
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
        title: AppController.viewMode === "viewer" && AppController.currentFileName.length > 0
               ? AppController.currentFileName
               : AppController.rootName

        actions: AppController.viewMode === "viewer"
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
                        onClicked: AppController.triggerAction("edit_location")
                    }

                    // Keep the prime folder in sight, or the folder Alt+Up points at
                    function reveal() {
                        let x = contentWidth
                        for (let i = 0; i < crumbRow.children.length; i++) {
                            const crumb = crumbRow.children[i]
                            if (crumb.modelData !== undefined && crumb.modelData.path === AppController.pendingPath)
                                x = crumb.x + crumb.width
                        }
                        contentX = Math.max(0, Math.min(contentWidth - width, x - width))
                    }
                    onContentWidthChanged: Qt.callLater(reveal)
                    onWidthChanged: Qt.callLater(reveal)
                    Connections {
                        target: AppController
                        function onPendingPathChanged() { Qt.callLater(crumbFlick.reveal) }
                    }

                    Row {
                        id: crumbRow
                        height: parent.height
                        spacing: 2

                        Repeater {
                            model: AppController.breadcrumbs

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
                                    font.bold: index === AppController.breadcrumbs.length - 1
                                    // Alt+Up points here; Enter makes it the prime folder
                                    readonly property bool navCursor: AppController.pendingPath === modelData.path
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
                                            AppController.openDirectory(targetPath)
                                        })
                                    }
                                }
                            }
                        }

                        // While viewing a photo: the way on from the prime folder to the photo, greyed out
                        Repeater {
                            model: {
                                const root = AppController.rootPath
                                const file = AppController.currentFilePath
                                if (AppController.viewMode !== "viewer" || root.length === 0
                                        || !file.startsWith(root + "/"))
                                    return []
                                const parts = file.substring(root.length + 1).split("/")
                                const out = []
                                let path = root
                                for (let i = 0; i < parts.length; i++) {
                                    path += "/" + parts[i]
                                    out.push({ label: parts[i], path: path, isFile: i === parts.length - 1 })
                                }
                                return out
                            }

                            delegate: Row {
                                required property var modelData
                                height: crumbRow.height
                                spacing: 2
                                opacity: 0.55

                                Kirigami.Icon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    source: "arrow-right"
                                    width: Kirigami.Units.iconSizes.small
                                    height: Kirigami.Units.iconSizes.small
                                }
                                QQC2.ToolButton {
                                    focusPolicy: Qt.NoFocus
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.label
                                    font.italic: modelData.isFile
                                    // The photo itself is where you are; the folders on the way can be opened
                                    onClicked: {
                                        if (modelData.isFile)
                                            return
                                        const targetPath = modelData.path
                                        Qt.callLater(function() { AppController.openDirectory(targetPath) })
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
                            AppController.openDirectory(location)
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
                                AppController.openDirectory(targetPath)
                            })
                        } else {
                            pathTextField.text = AppController.rootPath
                            rootWin.editingPath = true
                            pathTextField.forceActiveFocus()
                            pathTextField.selectAll()
                        }
                    }
                }

                // How the filter reads its text: regular expression, glob or fixed text
                QQC2.ToolButton {
                    id: filterModeButton
                    visible: AppController.viewMode === "overview"
                    readonly property var names: ["Regex", "Glob", "Text"]
                    text: names[AppController.searchMode] + " ▾"
                    onClicked: filterModeMenu.popup(filterModeButton, 0, filterModeButton.height)
                    QQC2.ToolTip.visible: hovered && !filterModeMenu.visible
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    QQC2.ToolTip.text: "How the filter reads what you type"
                    QQC2.Menu {
                        id: filterModeMenu
                        QQC2.MenuItem {
                            text: "Regular expression"
                            checkable: true
                            checked: AppController.searchMode === 0
                            onTriggered: { AppController.setSearchMode(0); rootWin.restoreCanvasFocus() }
                        }
                        QQC2.MenuItem {
                            text: "Glob pattern"
                            checkable: true
                            checked: AppController.searchMode === 1
                            onTriggered: { AppController.setSearchMode(1); rootWin.restoreCanvasFocus() }
                        }
                        QQC2.MenuItem {
                            text: "Fixed text"
                            checkable: true
                            checked: AppController.searchMode === 2
                            onTriggered: { AppController.setSearchMode(2); rootWin.restoreCanvasFocus() }
                        }
                    }
                }

                Kirigami.SearchField {
                    id: searchField
                    objectName: "searchField"
                    visible: AppController.viewMode === "overview"
                    Layout.preferredWidth: 200
                    placeholderText: ["Filter: regular expression…", "Filter: glob pattern…", "Filter: text…"][AppController.searchMode]
                    delaySearch: false
                    color: AppController.searchError.length > 0 ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
                    QQC2.ToolTip.visible: AppController.searchError.length > 0 && activeFocus
                    QQC2.ToolTip.text: AppController.searchError
                    onTextChanged: {
                        if (text !== AppController.searchQuery) {
                            AppController.setSearchQuery(text)
                        }
                    }
                    Keys.onEscapePressed: {
                        if (text.length > 0) {
                            text = ""
                        }
                        rootWin.restoreCanvasFocus()
                    }
                    Keys.onReturnPressed: rootWin.restoreCanvasFocus()
                    Keys.onDownPressed: rootWin.restoreCanvasFocus()
                }

                // The little (i): hover for the short version, click for the documentation
                QQC2.ToolButton {
                    id: filterHelpButton
                    visible: AppController.viewMode === "overview"
                    icon.name: "help-contextual"
                    display: QQC2.AbstractButton.IconOnly
                    text: "About the filter"
                    onClicked: filterHelpMenu.popup(filterHelpButton, 0, filterHelpButton.height)
                    QQC2.ToolTip.visible: hovered && !filterHelpMenu.visible
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    QQC2.ToolTip.text: AppController.searchMode === 0
                        ? "Regular expression (PCRE2), matched anywhere in a photo's path below this folder, ignoring case.\nExample: holiday/.*_0[1-3]  ·  \\.png$  ·  (coast|woods)\nNot followed by: coast_(*nla:01)  ·  not preceded by: (*nlb:coast_)01\nClick for the documentation."
                        : AppController.searchMode === 1
                        ? "Glob pattern: * any run of characters, ? one character, [abc] a set, [!abc] not in the set.\nWith a wildcard it must match the whole file name or path.\nClick for the documentation."
                        : "Fixed text, found anywhere in a photo's path below this folder, ignoring case.\nClick for the documentation."
                    QQC2.Menu {
                        id: filterHelpMenu
                        QQC2.MenuItem {
                            text: "Regular expressions (KDE documentation)"
                            icon.name: "help-contents"
                            onTriggered: Qt.openUrlExternally("https://docs.kde.org/trunk_kf6/en/kate/katepart/regular-expressions.html")
                        }
                        QQC2.MenuItem {
                            text: "Regular expression syntax used here (PCRE2)"
                            icon.name: "help-contents"
                            onTriggered: Qt.openUrlExternally("https://www.pcre.org/current/doc/html/pcre2syntax.html")
                        }
                        QQC2.MenuItem {
                            text: "Glob patterns (wildcards)"
                            icon.name: "help-contents"
                            onTriggered: Qt.openUrlExternally("https://doc.qt.io/qt-6/qregularexpression.html#wildcardToRegularExpression")
                        }
                    }
                }

                // Zoom of the whole view, and next to it the extra factor for images
                RowLayout {
                    visible: AppController.viewMode === "overview"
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
            if (AppController.treeFocused || AppController.aggregatesFocused)
                return "tree"
            if (AppController.pendingPath.length > 0)
                return "location"
            const widget = KeyNav.focusItem || rootWin.activeFocusItem
            for (let item = widget; item; item = item.parent) {
                if (item === locationBar)
                    return "location"
                if (item === statusBar)
                    return "status"
                if (item === fileTreeSidebar || item === aggregatePane)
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
            treeShown: canvasStage.leftShown
            mapShown: AppController.viewMode === "overview"
            rowWidth: canvasStage.width
            columnHeight: canvasStage.height + locationBar.height + statusBar.height
            naturalTop: locationBar.naturalHeight
            naturalBottom: statusBar.naturalHeight
            focusedPane: mainPage.focusedPane
            itemUnder: function(point) {
                return AppController.viewMode === "viewer" || overviewPage.itemUnder(point) // the viewed picture counts
            }
        }

        Item {
            id: canvasStage
            objectName: "canvasStage"
            anchors.fill: parent
            focus: true

            // The left column holds the folders panel and the aggregates pane (either, or both)
            readonly property bool leftShown: AppController.treeVisible || AppController.aggregatesVisible
            readonly property real leftWidth: leftShown ? Math.min(mainPage.shownTree, width - 220) : 0
            // With both shown the aggregates take the lower part; alone, the whole column
            readonly property real aggregatesHeight: !AppController.aggregatesVisible ? 0
                : (AppController.treeVisible ? Math.max(Kirigami.Units.gridUnit * 9, Math.round(height * 0.34)) : height)

            // ── Dolphin-style Folders Panel (Alt+F1 3-state) ─────────────────
            Rectangle {
                id: fileTreeSidebar
                objectName: "fileTreeSidebar"
                readonly property bool navContainer: true
                // Eases between zoom steps; follows the fingers during a pinch
                property real pinchZoom: 0
                property real zoom: pinchZoom > 0 ? pinchZoom : AppController.treeZoom
                Behavior on zoom {
                    enabled: !treePinch.active
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }
                visible: AppController.treeVisible
                height: parent.height - canvasStage.aggregatesHeight
                width: visible ? canvasStage.leftWidth : 0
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
                            AppController.setViewZoom(true, overviewPage.nearestZoom(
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
                            const p = AppController.treeCurrentFolder()
                            AppController.setTreeFocused(false)
                            Qt.callLater(function() { AppController.openDirectory(p) })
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
                                onClicked: AppController.setTreeVisible(false)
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
                            model: AppController.treeModel
                            currentIndex: -1

                            function revealCurrent() {
                                const row = AppController.treeCurrentIndex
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
                                target: AppController
                                function onTreeRevealRequested(row) {
                                    Qt.callLater(treeListView.revealCurrent)
                                }
                            }

                            function openContextMenu() {
                                const item = itemAtIndex(AppController.treeCurrentIndex)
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
                                highlighted: index === AppController.treeCurrentIndex
                                // Full strength only while the panel has the keyboard
                                opacity: highlighted && !AppController.treeFocused ? 0.6 : 1.0
                                readonly property real zoom: fileTreeSidebar.zoom
                                readonly property real iconSize: Kirigami.Units.iconSizes.small * zoom
                                font.pointSize: Kirigami.Theme.defaultFont.pointSize * zoom
                                leftPadding: Kirigami.Units.smallSpacing + depth * Kirigami.Units.gridUnit * zoom

                                readonly property color textColor: highlighted || down
                                                                   ? Kirigami.Theme.highlightedTextColor
                                                                   : Kirigami.Theme.textColor

                                onClicked: {
                                    AppController.setTreeFocused(true)
                                    canvasStage.forceActiveFocus()
                                    const r = index
                                    Qt.callLater(function() { AppController.treeClickRow(r) })
                                }
                                // Entering an entry hands the keyboard to that folder in the
                                // main view (the chevron and Left / Right expand)
                                onDoubleClicked: {
                                    const r = index
                                    Qt.callLater(function() { AppController.treeActivateRow(r) })
                                }

                                TapHandler {
                                    acceptedButtons: Qt.RightButton
                                    onTapped: {
                                        AppController.setTreeFocused(true)
                                        AppController.treeSelectRow(treeRow.index)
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
                                                AppController.setTreeFocused(true)
                                                canvasStage.forceActiveFocus()
                                                const r = treeRow.index
                                                Qt.callLater(function() { AppController.treeToggleExpand(r) })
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

                    KineticScroller {
                        anchors.fill: parent
                        target: treeListView
                        onZoomRequested: function(steps) { AppController.zoomView(true, steps) }
                    }
                    }
                }
            }

            // ── The Aggregates Pane (Alt+F2, the same three states as the folders panel) ──
            Rectangle {
                id: aggregatePane
                objectName: "aggregatePane"
                visible: AppController.aggregatesVisible
                x: 0
                y: parent.height - height
                width: canvasStage.leftWidth
                height: canvasStage.aggregatesHeight
                Kirigami.Theme.colorSet: Kirigami.Theme.View
                Kirigami.Theme.inherit: false
                color: Kirigami.Theme.backgroundColor

                // The age of each aggregate, kept current while the pane is on show
                property real now: Date.now()
                Timer {
                    interval: 1000
                    running: aggregatePane.visible
                    repeat: true
                    onTriggered: aggregatePane.now = Date.now()
                }
                function ago(created) {
                    const s = Math.max(0, Math.floor((now - created) / 1000))
                    if (s < 60) return s + "s ago"
                    if (s < 3600) return Math.floor(s / 60) + "m ago"
                    if (s < 86400) return Math.floor(s / 3600) + "h ago"
                    return Math.floor(s / 86400) + "d ago"
                }

                Kirigami.Separator {
                    visible: AppController.treeVisible
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                }

                AppMenu {
                    id: aggregateMenu
                    onVisibleChanged: rootWin.treeMenuOpen = visible
                    QQC2.MenuItem {
                        text: "Open"
                        icon.name: "view-list-icons"
                        onTriggered: Qt.callLater(function() { AppController.aggregateOpenRow(AppController.aggregateCurrent) })
                    }
                    QQC2.MenuItem {
                        text: "Rename…"
                        icon.name: "edit-rename"
                        onTriggered: Qt.callLater(function() { AppController.aggregateRequestRename() })
                    }
                    QQC2.MenuItem {
                        text: "Delete"
                        icon.name: "edit-delete"
                        onTriggered: Qt.callLater(function() { AppController.aggregateDeleteRow(AppController.aggregateCurrent) })
                    }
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
                                text: "Aggregates"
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
                                QQC2.ToolTip.text: rootWin.sc("Close Panel", "toggle_aggregates")
                                onClicked: AppController.setAggregatesVisible(false)
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        QQC2.ScrollView {
                            anchors.fill: parent

                            ListView {
                                id: aggregateListView
                                objectName: "aggregateListView"
                                readonly property bool navList: true
                                clip: true
                                boundsBehavior: Flickable.StopAtBounds
                                model: AppController.aggregates
                                currentIndex: -1

                                function revealCurrent() {
                                    const row = AppController.aggregateCurrent
                                    if (visible && row >= 0 && row < count)
                                        positionViewAtIndex(row, ListView.Contain)
                                }
                                Connections {
                                    target: AppController
                                    function onAggregatesStateChanged() { Qt.callLater(aggregateListView.revealCurrent) }
                                    function onAggregateRenameRequested(row) {
                                        const item = aggregateListView.itemAtIndex(row)
                                        if (item)
                                            item.startEditing()
                                    }
                                }

                                delegate: QQC2.ItemDelegate {
                                    id: aggRow
                                    required property int index
                                    required property var modelData
                                    property bool editing: false
                                    readonly property bool active: modelData.id === AppController.activeAggregate
                                    readonly property color textColor: highlighted || down
                                                                       ? Kirigami.Theme.highlightedTextColor
                                                                       : Kirigami.Theme.textColor

                                    function startEditing() {
                                        editing = true
                                        nameEdit.text = modelData.name
                                        nameEdit.forceActiveFocus()
                                        nameEdit.selectAll()
                                    }
                                    function finishEditing(save) {
                                        if (!editing)
                                            return
                                        editing = false
                                        const row = index
                                        const name = nameEdit.text
                                        AppController.setAggregatesFocused(true)
                                        canvasStage.forceActiveFocus()
                                        // The list is rebuilt by a rename, which ends this row
                                        if (save && name.trim().length > 0)
                                            Qt.callLater(function() { AppController.aggregateRenameRow(row, name) })
                                    }

                                    width: ListView.view.width
                                    focusPolicy: Qt.NoFocus
                                    highlighted: index === AppController.aggregateCurrent
                                    // Full strength only while the pane has the keyboard
                                    opacity: highlighted && !AppController.aggregatesFocused ? 0.6 : 1.0
                                    onClicked: {
                                        AppController.setAggregatesFocused(true)
                                        canvasStage.forceActiveFocus()
                                        AppController.aggregateSelectRow(index)
                                    }
                                    onDoubleClicked: {
                                        const r = index
                                        Qt.callLater(function() { AppController.aggregateOpenRow(r) })
                                    }
                                    TapHandler {
                                        acceptedButtons: Qt.RightButton
                                        onTapped: {
                                            AppController.setAggregatesFocused(true)
                                            AppController.aggregateSelectRow(aggRow.index)
                                            aggregateMenu.popup()
                                        }
                                    }
                                    QQC2.ToolTip.visible: hovered && !editing
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                    QQC2.ToolTip.text: modelData.summary + "\n" + modelData.root

                                    contentItem: RowLayout {
                                        spacing: Kirigami.Units.smallSpacing
                                        Kirigami.Icon {
                                            source: "view-list-icons"
                                            Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                            Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                        }
                                        QQC2.Label {
                                            visible: !aggRow.editing
                                            text: aggRow.modelData.name
                                            font.bold: aggRow.active
                                            elide: Text.ElideRight
                                            color: aggRow.textColor
                                            Layout.fillWidth: true
                                        }
                                        QQC2.TextField {
                                            id: nameEdit
                                            visible: aggRow.editing
                                            Layout.fillWidth: true
                                            onAccepted: aggRow.finishEditing(true)
                                            Keys.onEscapePressed: aggRow.finishEditing(false)
                                            onActiveFocusChanged: if (!activeFocus) aggRow.finishEditing(true)
                                        }
                                        QQC2.Label {
                                            visible: !aggRow.editing
                                            text: aggregatePane.ago(aggRow.modelData.created)
                                            font: Kirigami.Theme.smallFont
                                            color: aggRow.textColor
                                            opacity: 0.6
                                        }
                                    }
                                }

                                Kirigami.PlaceholderMessage {
                                    anchors.centerIn: parent
                                    width: parent.width - Kirigami.Units.gridUnit * 2
                                    visible: aggregateListView.count === 0
                                    text: "No aggregates yet"
                                    explanation: "Select photos or folders and press Ctrl+G"
                                }
                            }
                        }

                        KineticScroller {
                            anchors.fill: parent
                            target: aggregateListView
                        }
                    }
                }
            }

            Kirigami.Separator {
                id: treeDivider
                visible: canvasStage.leftShown
                x: canvasStage.leftWidth
                width: visible ? implicitWidth : 0
                height: parent.height
            }

            PaneHandle {
                resizer: paneResizer
                divider: "tree"
                visible: canvasStage.leftShown
                x: treeDivider.x - width / 2
                width: grip
                height: parent.height
            }
            PaneHandle {
                resizer: paneResizer
                divider: "map"
                visible: AppController.viewMode === "overview"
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
                x: canvasStage.leftWidth + treeDivider.width
                width: parent.width - x
                height: parent.height

                OverviewPage {
                    id: overviewPage
                    anchors.fill: parent
                    minimapWidth: mainPage.shownMap
                    visible: AppController.viewMode === "overview"
                    dropPath: rootWin.dropPath
                }

                PhotoViewerPage {
                    id: viewerPage
                    anchors.fill: parent
                    visible: AppController.viewMode === "viewer"
                }
            }
        }

        function openContextMenu() {
            if (AppController.treeFocused)
                treeListView.openContextMenu()
            else if (AppController.viewMode === "viewer")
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
            if (AppController.viewMode !== "overview")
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
                        let pos = AppController.totalPhotos > 0
                                  ? (AppController.currentIndex + 1) + " / " + AppController.totalPhotos
                                  : "0 photos"
                        if (AppController.selectedCount > 1)
                            return pos + " (" + AppController.selectedCount + " selected)"
                        return pos
                    }
                    font.family: "monospace"
                    font.bold: true
                    color: Kirigami.Theme.highlightColor
                }

                // Buffering bar while any folder is still being listed
                // Always there, greyed out when idle, so the text beside it never moves
                QQC2.ProgressBar {
                    enabled: AppController.loading
                    indeterminate: AppController.loading
                    value: 0
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 7
                }

                StatusText {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0 // take only what the others leave
                    font.family: "monospace"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    text: {
                        if (AppController.pendingPath.length > 0)
                            return AppController.pendingPath + "  (Left/Right to move, Enter to open, Esc to cancel)"
                        if (AppController.cursorFolderPath.length > 0 && AppController.cursorPhotoIndex < 0)
                            return AppController.cursorFolderPath + "  (folder)"
                        if (AppController.currentIndex < 0)
                            return AppController.rootPath
                        let rel = AppController.currentRelFolder === "."
                                  ? "./" + AppController.currentFileName
                                  : AppController.currentRelFolder + "/" + AppController.currentFileName
                        let dims = (AppController.currentImageWidth > 0 && AppController.currentImageHeight > 0)
                                   ? "  •  " + AppController.currentImageWidth + "×" + AppController.currentImageHeight + " px"
                                   : ""
                        let sz = AppController.currentFileSizeText.length > 0
                                 ? "  •  " + AppController.currentFileSizeText
                                 : ""
                        return rel + dims + sz
                    }
                }

                StatusText {
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    color: Kirigami.Theme.disabledTextColor
                    text: AppController.viewMode === "overview"
                          ? [rootWin.sc("Folders", "toggle_tree"), "Alt: Accelerators",
                             "Drag/Shift+Arrows: Select"].join(" • ")
                          : [rootWin.sc("Zoom Fit", "zoom_fit"), rootWin.sc("Overview", "close_viewer"),
                             "Wheel: Zoom"].join(" • ")
                }
            }
        }
    }
}
