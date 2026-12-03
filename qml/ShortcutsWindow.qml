import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.kde.kquickcontrols as KQuickControls

// Keyboard shortcut editor modelled on the System Settings "Shortcuts" page:
// each command has switchable default shortcuts and any number of custom ones.
Window {
    id: shortcutsWindow
    title: "Keyboard Shortcuts — M3ga Panopticon"
    width: Kirigami.Units.gridUnit * 34
    height: Kirigami.Units.gridUnit * 34
    minimumWidth: Kirigami.Units.gridUnit * 24
    minimumHeight: Kirigami.Units.gridUnit * 18
    flags: Qt.Dialog
    modality: Qt.ApplicationModal
    color: Kirigami.Theme.backgroundColor

    property string expandedName: ""
    readonly property var allActions: AppController.shortcutRevision >= 0 ? AppController.shortcutActions() : []
    readonly property var byName: {
        let map = {}
        for (const a of allActions)
            map[a.name] = a
        return map
    }
    // Only reassigned when the set of rows changes, so editing keeps the list still
    property var shownNames: []

    function updateShown() {
        const query = search.text.trim().toLowerCase()
        const names = allActions.filter(a => a.text.toLowerCase().includes(query)
                                             || a.summary.toLowerCase().includes(query)).map(a => a.name)
        if (names.join() !== shownNames.join())
            shownNames = names
    }

    // While a command is open, an edit must not filter it away from under the user
    onAllActionsChanged: if (expandedName.length === 0 || shownNames.length === 0) updateShown()
    Component.onCompleted: updateShown()

    // Adds a shortcut (replacing `oldKeys`, if given), asking before taking it from another command
    function assign(name, keys, oldKeys) {
        const holder = AppController.shortcutConflict(name, keys)
        if (holder.length > 0) {
            conflictDialog.pending = { name: name, keys: keys, oldKeys: oldKeys }
            conflictDialog.subtitle = "This shortcut is used by “" + holder + "”. Reassign it?"
            conflictDialog.open()
        } else {
            apply(name, keys, oldKeys)
        }
    }

    function apply(name, keys, oldKeys) {
        Qt.callLater(function() {
            if (oldKeys.length > 0)
                AppController.removeShortcut(name, oldKeys)
            AppController.addShortcut(name, keys)
        })
    }

    onVisibleChanged: {
        if (visible) {
            search.text = ""
            expandedName = ""
            updateShown()
            search.forceActiveFocus()
        }
    }

    Shortcut {
        sequence: "Escape"
        onActivated: shortcutsWindow.close()
    }

    Kirigami.PromptDialog {
        id: conflictDialog
        property var pending: null
        title: "Shortcut Conflict"
        standardButtons: Kirigami.Dialog.Yes | Kirigami.Dialog.No
        onAccepted: shortcutsWindow.apply(pending.name, pending.keys, pending.oldKeys)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Kirigami.Units.largeSpacing
        spacing: Kirigami.Units.largeSpacing

        Kirigami.SearchField {
            id: search
            Layout.fillWidth: true
            placeholderText: "Search commands or shortcuts…"
            delaySearch: false
            onTextChanged: shortcutsWindow.updateShown()
            KeyNavigation.tab: list
            Keys.onDownPressed: {
                if (list.count > 0) {
                    list.currentIndex = Math.max(0, list.currentIndex)
                    list.forceActiveFocus()
                }
            }
            Keys.onReturnPressed: Keys.downPressed(event)
        }

        Item {
        Layout.fillWidth: true
        Layout.fillHeight: true

        QQC2.ScrollView {
            anchors.fill: parent

            ListView {
                id: list
                objectName: "shortcutList"
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: shortcutsWindow.shownNames
                // Up and Down walk the commands; Enter or Space opens one, Right and Left open and close it
                activeFocusOnTab: true
                keyNavigationEnabled: true
                currentIndex: 0
                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                function toggleCurrent(open) {
                    const name = shortcutsWindow.shownNames[currentIndex]
                    if (name === undefined)
                        return
                    const isOpen = shortcutsWindow.expandedName === name
                    shortcutsWindow.expandedName = (open === undefined ? !isOpen : open) ? name : ""
                }
                Keys.onUpPressed: (event) => {
                    if (currentIndex <= 0)
                        search.forceActiveFocus()
                    else
                        decrementCurrentIndex()
                }
                Keys.onReturnPressed: toggleCurrent()
                Keys.onEnterPressed: toggleCurrent()
                Keys.onSpacePressed: toggleCurrent()
                Keys.onRightPressed: toggleCurrent(true)
                Keys.onLeftPressed: toggleCurrent(false)

                delegate: ColumnLayout {
                    id: entry
                    required property string modelData
                    required property int index
                    readonly property var info: shortcutsWindow.byName[modelData]
                    readonly property bool expanded: shortcutsWindow.expandedName === modelData
                    width: ListView.view.width
                    spacing: 0

                    QQC2.ItemDelegate {
                        Layout.fillWidth: true
                        focusPolicy: Qt.NoFocus // the list holds the keyboard
                        highlighted: list.activeFocus && list.currentIndex === entry.index
                        onClicked: {
                            list.currentIndex = entry.index
                            shortcutsWindow.expandedName = entry.expanded ? "" : entry.info.name
                        }

                        contentItem: RowLayout {
                            spacing: Kirigami.Units.smallSpacing
                            Kirigami.Icon {
                                source: entry.info.icon
                                Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                                Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: entry.info.text
                                elide: Text.ElideRight
                            }
                            QQC2.Label {
                                text: entry.info.scope
                                font: Kirigami.Theme.smallFont
                                opacity: 0.5
                            }
                            QQC2.Label {
                                text: entry.info.summary
                                opacity: 0.7
                            }
                            Kirigami.Icon {
                                source: entry.expanded ? "arrow-up" : "arrow-down"
                                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                            }
                        }
                    }

                    Loader {
                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.gridUnit * 2
                        Layout.bottomMargin: active ? Kirigami.Units.largeSpacing : 0
                        active: entry.expanded
                        visible: active

                        sourceComponent: ColumnLayout {
                            spacing: Kirigami.Units.smallSpacing

                            Kirigami.Heading {
                                level: 5
                                text: "Default shortcuts"
                                visible: entry.info.defaults.length > 0
                            }
                            Repeater {
                                model: entry.info.defaults
                                delegate: QQC2.CheckBox {
                                    required property var modelData
                                    text: modelData.label
                                    checked: modelData.enabled
                                    onToggled: {
                                        const name = entry.info.name
                                        const keys = modelData.keys
                                        const on = checked
                                        Qt.callLater(function() {
                                            AppController.setDefaultShortcutEnabled(name, keys, on)
                                        })
                                    }
                                }
                            }

                            Kirigami.Heading {
                                level: 5
                                text: "Custom shortcuts"
                            }
                            Repeater {
                                model: entry.info.custom
                                delegate: RowLayout {
                                    id: customRow
                                    required property var modelData
                                    KQuickControls.KeySequenceItem {
                                        keySequence: customRow.modelData.keys
                                        modifierlessAllowed: true
                                        multiKeyShortcutsAllowed: true
                                        showClearButton: false
                                        showCancelButton: true
                                        checkForConflictsAgainst: 0
                                        onKeySequenceModified: {
                                            // A string copy: the value itself changes with the property
                                            const recorded = AppController.portableKeys(keySequence)
                                            // Show the old key until the change is accepted
                                            keySequence = customRow.modelData.keys
                                            shortcutsWindow.assign(entry.info.name, recorded,
                                                                   customRow.modelData.keys)
                                        }
                                    }
                                    QQC2.ToolButton {
                                        icon.name: "edit-delete"
                                        text: "Remove"
                                        display: QQC2.AbstractButton.IconOnly
                                        QQC2.ToolTip.visible: hovered || visualFocus
                                        QQC2.ToolTip.text: "Remove " + customRow.modelData.label
                                        onClicked: {
                                            const name = entry.info.name
                                            const keys = customRow.modelData.keys
                                            Qt.callLater(function() { AppController.removeShortcut(name, keys) })
                                        }
                                    }
                                }
                            }

                            RowLayout {
                                spacing: Kirigami.Units.largeSpacing
                                QQC2.Label { text: "Add shortcut:" }
                                KQuickControls.KeySequenceItem {
                                    modifierlessAllowed: true
                                    multiKeyShortcutsAllowed: true
                                    showClearButton: false
                                    showCancelButton: true
                                    checkForConflictsAgainst: 0
                                    onKeySequenceModified: {
                                        const recorded = AppController.portableKeys(keySequence)
                                        keySequence = "" // ready for the next one
                                        shortcutsWindow.assign(entry.info.name, recorded, "")
                                    }
                                }
                            }
                            QQC2.Button {
                                icon.name: "edit-undo"
                                text: "Reset this command"
                                onClicked: {
                                    const name = entry.info.name
                                    Qt.callLater(function() { AppController.resetShortcut(name) })
                                }
                            }
                        }
                    }
                }
            }
        }

        KineticScroller {
            anchors.fill: parent
            target: list
        }
        }

        RowLayout {
            Layout.fillWidth: true
            QQC2.Button {
                icon.name: "document-revert"
                text: "Defaults"
                onClicked: AppController.resetAllShortcuts()
            }
            Item { Layout.fillWidth: true }
            QQC2.Button {
                icon.name: "dialog-close"
                text: "Close"
                onClicked: shortcutsWindow.close()
            }
        }
    }
}
