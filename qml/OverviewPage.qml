import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: overviewRoot
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    Rectangle {
        anchors.fill: parent
        color: Kirigami.Theme.backgroundColor
    }

    // Debounce width changes onto the next event-loop tick so model resets never
    // run mid-layout inside QQuickListView::geometryChange on Wayland!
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
        function onAdjustCellSizeRequested(delta) {
            appController.setCellSize(appController.cellSize + delta, Math.floor(overviewRoot.width))
        }
    }

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: Math.min(parent.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 28)
        visible: appController.totalPhotos === 0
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
        anchors.fill: parent
        anchors.leftMargin: Kirigami.Units.largeSpacing
        anchors.rightMargin: Kirigami.Units.largeSpacing
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        cacheBuffer: 900
        spacing: Kirigami.Units.mediumSpacing
        model: appController.rowModel

        QQC2.ScrollBar.vertical: QQC2.ScrollBar {
            policy: QQC2.ScrollBar.AsNeeded
        }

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

            width: (ListView.view ? ListView.view.width : overviewRoot.width - Kirigami.Units.largeSpacing * 2) - 14
            height: rowType === "header"
                    ? sectionHeaderCard.implicitHeight + (sectionIndex > 0 ? Kirigami.Units.largeSpacing * 1.5 : Kirigami.Units.smallSpacing)
                    : appController.cellSize + Kirigami.Units.gridUnit * 1.8

            // ── Kirigami ls -R Section Header ────────────────────────────────
            Kirigami.ShadowedRectangle {
                id: sectionHeaderCard
                visible: rowDelegate.rowType === "header"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                implicitHeight: headerLayout.implicitHeight + Kirigami.Units.largeSpacing * 1.5
                radius: Kirigami.Units.cornerRadius

                color: (!rowDelegate.isRoot && headerHover.hovered)
                       ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.12))
                       : Kirigami.Theme.alternateBackgroundColor

                border.width: 1
                border.color: (!rowDelegate.isRoot && headerHover.hovered)
                              ? Kirigami.Theme.highlightColor
                              : Qt.alpha(Kirigami.Theme.textColor, 0.14)

                shadow.size: 4
                shadow.yOffset: 1
                shadow.color: Qt.rgba(0, 0, 0, 0.08)

                HoverHandler {
                    id: headerHover
                    cursorShape: rowDelegate.isRoot ? Qt.ArrowCursor : Qt.PointingHandCursor
                }

                TapHandler {
                    enabled: !rowDelegate.isRoot && rowDelegate.folderPath.length > 0
                    onTapped: {
                        const targetDir = rowDelegate.folderPath
                        Qt.callLater(function() {
                            appController.openDirectory(targetDir)
                        })
                    }
                }

                ColumnLayout {
                    id: headerLayout
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Kirigami.Units.largeSpacing
                    anchors.rightMargin: Kirigami.Units.largeSpacing
                    spacing: Kirigami.Units.smallSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.mediumSpacing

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
                            Layout.maximumWidth: Math.max(140, rowDelegate.width * 0.45)
                        }

                        QQC2.Label {
                            visible: !rowDelegate.isRoot && headerHover.hovered
                            text: "Open folder →"
                            color: Kirigami.Theme.highlightColor
                            font.bold: true
                        }

                        Rectangle {
                            radius: height * 0.5
                            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.16)
                            border.width: 1
                            border.color: Qt.alpha(Kirigami.Theme.highlightColor, 0.35)
                            implicitWidth: badgeLabel.implicitWidth + Kirigami.Units.largeSpacing * 1.4
                            implicitHeight: badgeLabel.implicitHeight + Kirigami.Units.smallSpacing

                            QQC2.Label {
                                id: badgeLabel
                                anchors.centerIn: parent
                                text: rowDelegate.directCount === 1
                                      ? "1 photo"
                                      : rowDelegate.directCount + " photos"
                                font.pointSize: Kirigami.Theme.smallFont.pointSize
                                color: Kirigami.Theme.textColor
                            }
                        }
                    }

                    Kirigami.Separator {
                        visible: rowDelegate.childDirs && rowDelegate.childDirs.length > 0
                        Layout.fillWidth: true
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        visible: rowDelegate.childDirs && rowDelegate.childDirs.length > 0

                        Repeater {
                            model: rowDelegate.childDirs ? rowDelegate.childDirs : []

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

            // ── N-Column Kirigami Photo Cards Row ────────────────────────────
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

                        readonly property bool isSelected: modelData.globalIndex === appController.currentIndex

                        width: appController.cellSize
                        height: appController.cellSize + Kirigami.Units.gridUnit * 1.6
                        radius: Kirigami.Units.cornerRadius

                        color: isSelected
                               ? Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.highlightColor, 0.22))
                               : (tileMouse.containsMouse
                                  ? Kirigami.Theme.alternateBackgroundColor
                                  : Kirigami.Theme.backgroundColor)

                        border.width: isSelected ? 2 : 1
                        border.color: isSelected
                                      ? Kirigami.Theme.highlightColor
                                      : (tileMouse.containsMouse
                                         ? Qt.alpha(Kirigami.Theme.highlightColor, 0.55)
                                         : Qt.alpha(Kirigami.Theme.textColor, 0.16))

                        shadow.size: isSelected ? 8 : 5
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
                            font.bold: photoCard.isSelected
                            color: Kirigami.Theme.textColor
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideMiddle
                        }

                        MouseArea {
                            id: tileMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                appController.selectPhoto(photoCard.modelData.globalIndex)
                            }
                            onDoubleClicked: {
                                const idx = photoCard.modelData.globalIndex
                                Qt.callLater(function() {
                                    appController.openPhotoAt(idx)
                                })
                            }
                        }
                    }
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
