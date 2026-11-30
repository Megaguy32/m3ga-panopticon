import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: rootWin
    visible: true
    width: 1240
    height: 800
    minimumWidth: 680
    minimumHeight: 460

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
    readonly property bool modalOpen: aboutDialog.visible || mainGlobalDrawer.drawerOpen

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

    // Clean, zero-warning Kirigami Dialog for Keyboard Shortcuts & About
    Kirigami.Dialog {
        id: aboutDialog
        title: "Photos Overview — Shortcuts & About"
        preferredWidth: Kirigami.Units.gridUnit * 28
        standardButtons: Kirigami.Dialog.Close
        padding: Kirigami.Units.largeSpacing

        ColumnLayout {
            spacing: Kirigami.Units.mediumSpacing

            RowLayout {
                spacing: Kirigami.Units.largeSpacing
                Kirigami.Icon {
                    source: "folder-pictures"
                    Layout.preferredWidth: Kirigami.Units.iconSizes.large
                    Layout.preferredHeight: Kirigami.Units.iconSizes.large
                }
                ColumnLayout {
                    spacing: 2
                    Kirigami.Heading {
                        level: 2
                        text: "Photos Overview 0.2.1"
                    }
                    QQC2.Label {
                        text: "Built with Rust, Qt6 QML & KDE Kirigami"
                        color: Kirigami.Theme.disabledTextColor
                    }
                }
            }

            Kirigami.Separator { Layout.fillWidth: true }

            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.family: "monospace"
                text: "• Arrows: Navigate 2D overview grid / Prev & Next photo\n" +
                      "• Enter / Esc: Open selected photo / Return to overview\n" +
                      "• Alt+Up / Alt+Down: Parent folder / Enter photo's subfolder\n" +
                      "• Alt+Left / Alt+Right: Folder history Back / Forward\n" +
                      "• 1 / 2 / 3 / 4 / 8 / 9: Persistent 100%..1600% zoom\n" +
                      "• + / − / Wheel: Zoom in/out (locked across photos)\n" +
                      "• 0 or F: Reset to Fit-to-Window\n" +
                      "• G: Toggle 1px pixel grid (≥600% zoom)\n" +
                      "• WASD / Drag: Pan zoomed image"
            }
        }
    }

    // Separate Overview & Viewer action lists so Kirigami ActionToolBar never cancels
    // async delegate incubation on hidden actions!
    property list<Kirigami.Action> overviewActions: [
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
            onTriggered: appController.moveLeft()
        },
        Kirigami.Action {
            icon.name: "arrow-right"
            text: "Next"
            tooltip: "Next Photo — Keeps Zoom (Right)"
            enabled: appController.currentIndex >= 0 && appController.currentIndex < appController.totalPhotos - 1
            displayHint: Kirigami.DisplayHint.IconOnly
            onTriggered: appController.moveRight()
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

    // ── KDE Kirigami Global Hamburger / Sidebar Drawer ───────────────────────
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
                text: "Refresh"
                icon.name: "view-refresh"
                onTriggered: Qt.callLater(function() { appController.refresh() })
            },
            Kirigami.Action {
                separator: true
            },
            Kirigami.Action {
                text: "Shortcuts & About"
                icon.name: "help-about"
                onTriggered: aboutDialog.open()
            },
            Kirigami.Action {
                text: "Quit"
                icon.name: "application-exit"
                onTriggered: Qt.quit()
            }
        ]
    }

    // ── Main Kirigami Page (Overview + Pixel-Exact Viewer) ───────────────────
    pageStack.initialPage: Kirigami.Page {
        id: mainPage
        padding: 0
        title: appController.viewMode === "viewer" && appController.currentFileName.length > 0
               ? appController.currentFileName
               : appController.rootName

        actions: appController.viewMode === "viewer"
                 ? rootWin.viewerActions
                 : rootWin.overviewActions

        // ── Dolphin-style Kirigami Location Breadcrumbs & Filter Sub-Header ──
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
                    Layout.preferredWidth: 210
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
                        Layout.preferredWidth: 96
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

        // ── Overview + Pixel-Exact Viewer Stage ──────────────────────────────
        Item {
            id: canvasStage
            anchors.fill: parent
            focus: true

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
                    text: appController.totalPhotos > 0
                          ? (appController.currentIndex + 1) + " / " + appController.totalPhotos
                          : "0 photos"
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
                          ? "Arrows: Navigate • Enter: View • Alt+Up: Parent"
                          : "Left/Right: Prev/Next (Zoom Kept) • 1/2/8/0/Wheel: Zoom • Esc: Overview"
                }
            }
        }
    }
}
