import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami

// About: the icon, the name and version, what the program is, and where to find it
Window {
    id: aboutWindow
    title: "About M3ga Panopticon"
    width: Kirigami.Units.gridUnit * 32
    height: Kirigami.Units.gridUnit * 30
    minimumWidth: Kirigami.Units.gridUnit * 26
    minimumHeight: Kirigami.Units.gridUnit * 26
    flags: Qt.Dialog
    color: Kirigami.Theme.backgroundColor

    readonly property var info: AppController.aboutInfo()

    Shortcut {
        sequence: "Escape"
        onActivated: aboutWindow.close()
    }

    Rectangle {
        id: stage
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: Kirigami.Units.gridUnit * 13
        // A soft light behind the icon, in the theme's own colours
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.alpha(Kirigami.Theme.highlightColor, 0.20) }
            GradientStop { position: 1.0; color: "transparent" }
        }

        Image {
            id: logo
            anchors.centerIn: parent
            width: Kirigami.Units.gridUnit * 10
            height: width
            source: "qrc:/icons/io.github.megaguy32.panopticon.svg"
            sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
            smooth: true
            mipmap: true

            // A gentle rise when the window opens
            opacity: 0
            scale: 0.92
            NumberAnimation on opacity { running: aboutWindow.visible; from: 0; to: 1; duration: Kirigami.Units.longDuration * 2; easing.type: Easing.OutCubic }
            NumberAnimation on scale { running: aboutWindow.visible; from: 0.92; to: 1; duration: Kirigami.Units.longDuration * 2; easing.type: Easing.OutCubic }
        }
    }

    ColumnLayout {
        anchors { left: parent.left; right: parent.right; top: stage.bottom; bottom: parent.bottom
                  margins: Kirigami.Units.largeSpacing * 2; topMargin: 0 }
        spacing: Kirigami.Units.smallSpacing

        Kirigami.Heading {
            Layout.alignment: Qt.AlignHCenter
            level: 1
            text: info.name
        }
        QQC2.Label {
            Layout.alignment: Qt.AlignHCenter
            text: "Version " + info.version
            opacity: 0.7
        }
        QQC2.Label {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: "Every photo under a folder at once, ls -R style, and a pixel-exact viewer for KDE Plasma."
        }
        Item { Layout.fillHeight: true }

        Kirigami.FormLayout {
            Layout.alignment: Qt.AlignHCenter
            Kirigami.UrlButton {
                Kirigami.FormData.label: "GitHub:"
                url: info.homepage
            }
            Kirigami.UrlButton {
                Kirigami.FormData.label: "Release:"
                url: info.release
                text: "v" + info.version + " release notes"
            }
            Kirigami.UrlButton {
                Kirigami.FormData.label: "Report a bug:"
                url: info.bugs
            }
            QQC2.Label {
                Kirigami.FormData.label: "License:"
                text: info.license
            }
            QQC2.Label {
                Kirigami.FormData.label: "Built with:"
                text: "Rust, Qt " + info.qt + ", KDE Frameworks " + info.frameworks
            }
        }
        Item { Layout.fillHeight: true }

        QQC2.Button {
            Layout.alignment: Qt.AlignHCenter
            text: "Close"
            icon.name: "dialog-close"
            onClicked: aboutWindow.close()
        }
    }
}
