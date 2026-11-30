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
                                      || mainGlobalDrawer.drawerOpen
                                      || overviewPage.contextMenuOpen
                                      || viewerPage.contextMenuOpen

    function restoreCanvasFocus() {
        editingPath = false
        canvasStage.forceActiveFocus()
    }

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    pageStack.globalToolBar.showNavigationButtons: Kirigami.ApplicationHeaderStyle.NoNavigationButtons

    Connections {
        target: appController
        function onOpenFolderDialogRequested() {
            folderDialog.open()
        }
        function onFocusPathBarRequested() {
            pathTextField.text = appController.rootPath
            rootWin.editingPath = true
            pathTextField.forceActiveFocus()
            pathTextField.selectAll()
        }
        function onFocusSearchBarRequested() {
            searchField.forceActiveFocus()
            searchField.selectAll()
        }
        function onOpenSettingsRequested() {
            settingsDialog.open()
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

    // ── Settings & Keyboard Shortcuts Dialog (Ctrl+,) ────────────────────────
    Kirigami.Dialog {
        id: settingsDialog
        title: "Settings & Keyboard Shortcuts"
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

            Kirigami.Heading {
                level: 3
                text: "Keyboard Shortcuts"
            }

            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.family: "monospace"
                text: "• Alt+F1: File Tree Sidebar (Hidden → Show+Focus → Hide)\n" +
                      "• Alt+': Collapse / Expand current or selected folders\n" +
                      "• Arrows: Clear selection & move cursor (shows undo banner)\n" +
                      "• Ctrl+Arrows / Ctrl+Space: Move cursor / Toggle selection\n" +
                      "• Shift+Arrows: Range select photos & folders\n" +
                      "• Ctrl+Shift+Z (or Alt+Z): Restore cleared multi-selection\n" +
                      "• Ctrl+C / Ctrl+Shift+C / Ctrl+Alt+C: Copy files / image / path\n" +
                      "• Ctrl+X / Ctrl+V: Cut / Paste into current or chosen folder\n" +
                      "• Enter / Esc: Open photo / Return to overview\n" +
                      "• Alt+Up / Alt+Down: Parent folder / Enter photo's subfolder\n" +
                      "• 1 / 2 / 4 / 8 / 9 / 0 / Wheel: Persistent pixel-exact zoom"
            }
        }
    }

    // Separate Overview & Viewer action lists for zero ActionToolBar warnings
    property list<Kirigami.Action> overviewActions: [
        Kirigami.Action {
            icon.name: "view-sidetree"
            text: "Folders"
            tooltip: "Toggle / Focus Left File Tree Sidebar (Alt+F1)"
            checkable: true
            checked: appController.treeVisible
            onTriggered: appController.toggleFileTreeFocus()
        },
        Kirigami.Action {
            icon.name: "go-previous"
            text: "Back"
            tooltip: "Back in Folder History (Alt+Left)"
            enabled: appController.canGoBack
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: Qt.callLater(function() { appController.goBack() })
        },
        Kirigami.Action {
            icon.name: "go-next"
            text: "Forward"
            tooltip: "Forward in Folder History (Alt+Right)"
            enabled: appController.canGoForward
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: Qt.callLater(function() { appController.goForward() })
        },
        Kirigami.Action {
            icon.name: "go-up"
            text: "Up"
            tooltip: "Go Up to Parent Directory (Alt+Up)"
            enabled: appController.canGoUp
            onTriggered: Qt.callLater(function() { appController.goUpDirectory() })
        },
        Kirigami.Action {
            icon.name: "folder-open"
            text: "Open…"
            tooltip: "Open Folder (Ctrl+O)"
            onTriggered: folderDialog.open()
        },
        Kirigami.Action {
            separator: true
        },
        Kirigami.Action {
            icon.name: "view-list-tree"
            text: "ls -R"
            tooltip: "Toggle Recursive Child Folder Overview (R)"
            checkable: true
            checked: appController.recursive
            onTriggered: Qt.callLater(function() { appController.toggleRecursive() })
        },
        Kirigami.Action {
            icon.name: "view-preview"
            text: "View Photo"
            tooltip: "Open Selected Photo (Enter)"
            enabled: appController.currentIndex >= 0
            onTriggered: Qt.callLater(function() { appController.openSelectedPhoto() })
        }
    ]

    property list<Kirigami.Action> viewerActions: [
        Kirigami.Action {
            icon.name: "go-up"
            text: "Up"
            tooltip: "Go Up to Parent Directory (Alt+Up)"
            enabled: appController.canGoUp
            onTriggered: Qt.callLater(function() { appController.goUpDirectory() })
        },
        Kirigami.Action {
            icon.name: "view-grid"
            text: "Overview"
            tooltip: "Return to Recursive ls-R Overview (Esc / Enter)"
            onTriggered: Qt.callLater(function() { appController.closeViewer() })
        },
        Kirigami.Action {
            separator: true
        },
        Kirigami.Action {
            icon.name: "arrow-left"
            text: "Prev"
            tooltip: "Previous Photo — Keeps Zoom (Left)"
            enabled: appController.currentIndex > 0
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: appController.moveLeft(0)
        },
        Kirigami.Action {
            icon.name: "arrow-right"
            text: "Next"
            tooltip: "Next Photo — Keeps Zoom (Right)"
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
            tooltip: "Fit to Window (0 or F)"
            checkable: true
            checked: appController.zoomMode === "fit"
            onTriggered: appController.resetZoomToFit()
        },
        Kirigami.Action {
            icon.name: "zoom-original"
            text: "100%"
            tooltip: "Persistent 1:1 Native Pixels (1)"
            checkable: true
            checked: appController.zoomMode === "explicit" && Math.abs(appController.zoomFactor - 1.0) < 0.01
            onTriggered: appController.setExplicitZoom(1.0)
        },
        Kirigami.Action {
            text: "200%"
            tooltip: "Persistent 200% Zoom Across Photos (2)"
            checkable: true
            checked: appController.zoomMode === "explicit" && Math.abs(appController.zoomFactor - 2.0) < 0.01
            onTriggered: appController.setExplicitZoom(2.0)
        },
        Kirigami.Action {
            text: "800%"
            tooltip: "Persistent 800% Pixel-Level Zoom (8)"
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
            tooltip: "Toggle 1px Pixel Grid at ≥600% Zoom (G)"
            checkable: true
            checked: appController.showPixelGrid
            onTriggered: appController.togglePixelGrid()
        }
    ]

    // ── KDE Kirigami Global Hamburger Drawer ─────────────────────────────────
    globalDrawer: Kirigami.GlobalDrawer {
        id: mainGlobalDrawer
        title: "Photos Overview"
        titleIcon: "folder-pictures"
        isMenu: true

        actions: [
            Kirigami.Action {
                text: "Open Folder…"
                icon.name: "folder-open"
                onTriggered: folderDialog.open()
            },
            Kirigami.Action {
                text: "File Tree Sidebar (Alt+F1)"
                icon.name: "view-sidetree"
                checkable: true
                checked: appController.treeVisible
                onTriggered: appController.toggleFileTreeFocus()
            },
            Kirigami.Action {
                text: "Parent Directory (Alt+Up)"
                icon.name: "go-up"
                enabled: appController.canGoUp
                onTriggered: Qt.callLater(function() { appController.goUpDirectory() })
            },
            Kirigami.Action {
                separator: true
            },
            Kirigami.Action {
                text: "Recursive Subfolders (ls -R)"
                icon.name: "view-list-tree"
                checkable: true
                checked: appController.recursive
                onTriggered: Qt.callLater(function() { appController.toggleRecursive() })
            },
            Kirigami.Action {
                text: "Show Empty Subfolders"
                icon.name: "folder"
                checkable: true
                checked: appController.showEmptyFolders
                onTriggered: Qt.callLater(function() { appController.toggleShowEmptyFolders() })
            },
            Kirigami.Action {
                text: "Collapse / Expand Folder (Alt+')"
                icon.name: "view-list-details"
                onTriggered: Qt.callLater(function() { appController.toggleCollapseSelectedOrCurrent() })
            },
            Kirigami.Action {
                text: "Refresh (F5)"
                icon.name: "view-refresh"
                onTriggered: Qt.callLater(function() { appController.refresh() })
            },
            Kirigami.Action {
                separator: true
            },
            Kirigami.Action {
                text: "Settings & Shortcuts… (Ctrl+,)"
                icon.name: "configure"
                onTriggered: settingsDialog.open()
            },
            Kirigami.Action {
                text: "Quit"
                icon.name: "application-exit"
                onTriggered: Qt.quit()
            }
        ]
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
            Kirigami.Theme.colorSet: Kirigami.Theme.Header
            Kirigami.Theme.inherit: false
            color: Kirigami.Theme.backgroundColor
            implicitHeight: subHeaderRow.implicitHeight + Kirigami.Units.smallSpacing * 2 + 1

            RowLayout {
                id: subHeaderRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Kirigami.Units.smallSpacing
                anchors.leftMargin: Kirigami.Units.largeSpacing
                anchors.rightMargin: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.mediumSpacing

                Flickable {
                    visible: !rootWin.editingPath
                    Layout.fillWidth: true
                    implicitHeight: 30
                    contentWidth: crumbRow.implicitWidth
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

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

                QQC2.TextField {
                    id: pathTextField
                    objectName: "pathTextField"
                    visible: rootWin.editingPath
                    Layout.fillWidth: true
                    font.family: "monospace"
                    selectByMouse: true
                    placeholderText: "Enter directory path…"
                    onAccepted: {
                        const targetPath = text
                        rootWin.restoreCanvasFocus()
                        Qt.callLater(function() {
                            appController.openDirectory(targetPath)
                        })
                    }
                    Keys.onEscapePressed: rootWin.restoreCanvasFocus()
                }

                QQC2.ToolButton {
                    focusPolicy: Qt.NoFocus
                    icon.name: rootWin.editingPath ? "dialog-ok-apply" : "edit-entry"
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.text: "Edit Location Path (Ctrl+L)"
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

                RowLayout {
                    visible: appController.viewMode === "overview"
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Icon {
                        source: "zoom-out"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }

                    QQC2.Slider {
                        focusPolicy: Qt.NoFocus
                        Layout.preferredWidth: 90
                        from: 96
                        to: 360
                        stepSize: 12
                        value: appController.cellSize
                        onMoved: {
                            appController.setCellSize(Math.round(value), Math.floor(overviewPage.width))
                        }
                    }

                    Kirigami.Icon {
                        source: "zoom-in"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }
                }
            }

            Kirigami.Separator {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
            }
        }

        // ── Main Content Row: Expandable Left File Tree + Overview / Viewer ──
        RowLayout {
            id: canvasStage
            anchors.fill: parent
            spacing: 0
            focus: true

            // ── Left Expandable File Tree Sidemenu (Alt+F1 3-state) ──────────
            Rectangle {
                id: fileTreeSidebar
                objectName: "fileTreeSidebar"
                visible: appController.treeVisible
                Layout.fillHeight: true
                Layout.preferredWidth: 260
                Kirigami.Theme.colorSet: Kirigami.Theme.Window
                Kirigami.Theme.inherit: false
                color: Kirigami.Theme.backgroundColor

                border.width: appController.treeFocused ? 2 : 0
                border.color: Kirigami.Theme.highlightColor

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 34
                        color: appController.treeFocused
                               ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.18))
                               : Kirigami.Theme.alternateBackgroundColor

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Kirigami.Units.mediumSpacing
                            anchors.rightMargin: Kirigami.Units.smallSpacing
                            spacing: Kirigami.Units.smallSpacing

                            Kirigami.Icon {
                                source: "view-sidetree"
                                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                            }

                            QQC2.Label {
                                text: appController.treeFocused ? "Folders (Focused)" : "Folders"
                                font.bold: true
                                color: appController.treeFocused ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
                                Layout.fillWidth: true
                            }

                            QQC2.Label {
                                text: "Alt+F1"
                                font.family: "monospace"
                                font.pointSize: Kirigami.Theme.smallFont.pointSize
                                color: Kirigami.Theme.disabledTextColor
                            }

                            QQC2.ToolButton {
                                focusPolicy: Qt.NoFocus
                                implicitWidth: 24
                                implicitHeight: 24
                                icon.name: "window-close"
                                onClicked: appController.setTreeVisible(false)
                            }
                        }
                    }

                    Kirigami.Separator { Layout.fillWidth: true }

                    ListView {
                        id: treeListView
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        model: appController.treeModel
                        currentIndex: appController.treeCurrentIndex

                        QQC2.ScrollBar.vertical: QQC2.ScrollBar {
                            policy: QQC2.ScrollBar.AsNeeded
                        }

                        Connections {
                            target: appController
                            function onTreeStateChanged() {
                                if (appController.treeCurrentIndex >= 0 && appController.treeCurrentIndex < treeListView.count) {
                                    treeListView.positionViewAtIndex(appController.treeCurrentIndex, ListView.Contain)
                                }
                            }
                        }

                        delegate: Rectangle {
                            id: treeRowDelegate
                            required property int index
                            required property string name
                            required property string path
                            required property string relPath
                            required property int depth
                            required property bool hasChildren
                            required property bool isExpanded
                            required property int photoCount
                            required property bool inMainPane

                            readonly property bool isCurrent: index === appController.treeCurrentIndex

                            width: treeListView.width
                            height: 30
                            color: isCurrent
                                   ? Qt.alpha(Kirigami.Theme.highlightColor, appController.treeFocused ? 0.30 : 0.14)
                                   : (treeRowMouse.containsMouse
                                      ? Qt.alpha(Kirigami.Theme.highlightColor, 0.08)
                                      : "transparent")

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 6 + treeRowDelegate.depth * 14
                                anchors.rightMargin: 8
                                spacing: 4

                                Item {
                                    Layout.preferredWidth: 18
                                    Layout.preferredHeight: 18

                                    Kirigami.Icon {
                                        anchors.fill: parent
                                        visible: treeRowDelegate.hasChildren
                                        source: treeRowDelegate.isExpanded ? "go-down" : "go-next"
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: treeRowDelegate.hasChildren
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            appController.setTreeFocused(true)
                                            const r = treeRowDelegate.index
                                            Qt.callLater(function() {
                                                appController.treeToggleExpand(r)
                                            })
                                        }
                                    }
                                }

                                Kirigami.Icon {
                                    source: treeRowDelegate.depth === 0 ? "folder-pictures" : "folder"
                                    opacity: treeRowDelegate.inMainPane ? 1.0 : 0.55
                                    Layout.preferredWidth: 16
                                    Layout.preferredHeight: 16
                                }

                                QQC2.Label {
                                    text: treeRowDelegate.name
                                    elide: Text.ElideRight
                                    font.bold: treeRowDelegate.isCurrent || treeRowDelegate.depth === 0
                                    color: treeRowDelegate.inMainPane
                                           ? Kirigami.Theme.textColor
                                           : Kirigami.Theme.disabledTextColor
                                    Layout.fillWidth: true
                                }

                                QQC2.Label {
                                    visible: treeRowDelegate.photoCount > 0
                                    text: treeRowDelegate.photoCount
                                    font.family: "monospace"
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                    color: Kirigami.Theme.disabledTextColor
                                }
                            }

                            MouseArea {
                                id: treeRowMouse
                                anchors.fill: parent
                                anchors.leftMargin: 24 + treeRowDelegate.depth * 14
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    appController.setTreeFocused(true)
                                    const r = treeRowDelegate.index
                                    Qt.callLater(function() {
                                        appController.treeActivateRow(r)
                                    })
                                }
                                onDoubleClicked: {
                                    const r = treeRowDelegate.index
                                    Qt.callLater(function() {
                                        appController.treeActivateRow(r)
                                        appController.setTreeFocused(false)
                                    })
                                }
                            }
                        }
                    }
                }
            }

            Kirigami.Separator {
                visible: appController.treeVisible
                Layout.fillHeight: true
            }

            // ── Right Main Pane: Overview + Pixel-Exact Viewer ───────────────
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                OverviewPage {
                    id: overviewPage
                    anchors.fill: parent
                    visible: appController.viewMode === "overview"
                }

                PhotoViewerPage {
                    id: viewerPage
                    anchors.fill: parent
                    visible: appController.viewMode === "viewer"
                }
            }
        }

        // ── Kirigami Theme-Aware Status Footer ───────────────────────────────
        footer: Rectangle {
            Kirigami.Theme.colorSet: Kirigami.Theme.Window
            Kirigami.Theme.inherit: false
            color: Kirigami.Theme.backgroundColor
            implicitHeight: statusRow.implicitHeight + Kirigami.Units.smallSpacing * 2 + 1

            Kirigami.Separator {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
            }

            RowLayout {
                id: statusRow
                anchors.fill: parent
                anchors.leftMargin: Kirigami.Units.largeSpacing
                anchors.rightMargin: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.largeSpacing

                QQC2.Label {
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

                QQC2.Label {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    font.family: "monospace"
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    color: Kirigami.Theme.textColor
                    text: {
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

                QQC2.Label {
                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                    color: Kirigami.Theme.disabledTextColor
                    elide: Text.ElideRight
                    text: appController.viewMode === "overview"
                          ? "Alt+F1: Tree • Alt+': Fold • Ctrl+Space/Shift+Arrows: Select"
                          : "Left/Right: Prev/Next (Zoom Kept) • 1/2/8/0/Wheel: Zoom • Esc: Overview"
                }
            }
        }
    }
}
