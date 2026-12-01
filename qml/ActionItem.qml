import QtQuick
import QtQuick.Controls as QQC2

// A menu entry for a configurable command: its text, icon and current shortcut
QQC2.MenuItem {
    required property string command

    text: {
        const keys = appController.shortcutRevision >= 0 ? appController.shortcutLabel(command) : ""
        const label = appController.actionText(command)
        return keys.length > 0 ? label + " (" + keys + ")" : label
    }
    icon.name: appController.actionIcon(command)
    onTriggered: appController.triggerAction(command)
}
