import QtQuick
import QtQuick.Controls as QQC2

// A menu entry for a configurable command: its text, icon and current shortcut
QQC2.MenuItem {
    required property string command

    text: {
        const keys = AppController.shortcutRevision >= 0 ? AppController.shortcutLabel(command) : ""
        const label = AppController.actionText(command)
        return keys.length > 0 ? label + " (" + keys + ")" : label
    }
    icon.name: AppController.actionIcon(command)
    onTriggered: AppController.triggerAction(command)
}
