import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Editable location, modelled on the one in KDE's file dialog: completion as you
// type (KUrlCompletion), recent folders, "~", "$VARIABLES" and relative paths.
// Ctrl+Space completes; Tab keeps moving keyboard focus.
QQC2.TextField {
    id: field

    signal chosen(string location)
    signal cancelled()

    property var matches: []
    property bool showingHistory: false

    font.family: "monospace"
    selectByMouse: true
    placeholderText: "Enter a folder location"

    function showMatches(list, history) {
        showingHistory = history
        // Folders in natural order; history stays most recent first
        matches = history ? list : Array.from(list).sort(
            (a, b) => a.localeCompare(b, undefined, { numeric: true }))
        suggestions.currentIndex = -1
        if (list.length > 0)
            popup.open()
        else
            popup.close()
    }

    function showHistory() {
        showMatches(AppController.recentLocations, true)
    }

    function take(index) {
        text = matches[index]
        cursorPosition = text.length
        showingHistory = false
        AppController.requestCompletions(text) // go on into the chosen folder
    }

    function commonPrefix(list) {
        let prefix = list[0] ?? ""
        for (const item of list) {
            while (!item.startsWith(prefix))
                prefix = prefix.slice(0, -1)
        }
        return prefix
    }

    function complete() {
        if (suggestions.currentIndex >= 0 && popup.opened) {
            take(suggestions.currentIndex)
        } else if (!popup.opened || matches.length === 0) {
            showingHistory = false
            AppController.requestCompletions(text)
        } else if (matches.length === 1) {
            take(0)
        } else {
            const prefix = commonPrefix(matches)
            if (prefix.length > text.length) {
                text = prefix
                AppController.requestCompletions(text)
            } else {
                suggestions.currentIndex = 0
            }
        }
    }

    onTextEdited: {
        showingHistory = false
        AppController.requestCompletions(text)
    }
    onActiveFocusChanged: if (!activeFocus) popup.close()
    onVisibleChanged: if (!visible) popup.close()

    Connections {
        target: AppController
        function onCompletionsReady(list) {
            if (field.activeFocus && !field.showingHistory && field.text.length > 0)
                field.showMatches(list.filter(item => item !== field.text), false)
        }
    }

    Keys.priority: Keys.BeforeItem
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
            complete()
        } else if (event.key === Qt.Key_Down) {
            if (!popup.opened)
                showHistory()
            suggestions.incrementCurrentIndex()
        } else if (event.key === Qt.Key_Up && popup.opened) {
            suggestions.decrementCurrentIndex()
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            const picked = popup.opened && suggestions.currentIndex >= 0
            const location = picked ? matches[suggestions.currentIndex] : text
            popup.close()
            chosen(location)
        } else if (event.key === Qt.Key_Escape) {
            if (popup.opened)
                popup.close()
            else
                cancelled()
        } else {
            return
        }
        event.accepted = true
    }

    QQC2.Popup {
        id: popup
        y: field.height
        width: field.width
        height: Math.min(suggestions.contentHeight + topPadding + bottomPadding,
                         Kirigami.Units.gridUnit * 18)
        padding: 1
        focus: false
        closePolicy: QQC2.Popup.CloseOnPressOutsideParent

        contentItem: QQC2.ScrollView {
            ListView {
                id: suggestions
                clip: true
                model: field.matches
                currentIndex: -1
                delegate: QQC2.ItemDelegate {
                    required property string modelData
                    required property int index
                    width: ListView.view.width
                    focusPolicy: Qt.NoFocus
                    highlighted: ListView.isCurrentItem
                    icon.name: field.showingHistory ? "document-open-recent" : "folder"
                    text: modelData
                    onClicked: field.take(index)
                }
            }
        }
    }
}
