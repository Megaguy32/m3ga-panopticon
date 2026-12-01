import QtQuick
import QtQuick.Controls as QQC2

// A menu in the desktop style. The style's list view also reacts to the arrow
// keys, which walks the highlight onto separators; the menu's own navigation,
// which skips them, is left to handle the keys alone.
QQC2.Menu {
    Component.onCompleted: contentItem.keyNavigationEnabled = false
}
