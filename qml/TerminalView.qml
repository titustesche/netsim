import QtQuick
import QtQuick.Controls.Basic

// Scrollback plus an input line for a device's command line.
Rectangle {
    id: root
    property var terminal: null
    color: Theme.dark ? "#0c0d10" : "#11141a"
    readonly property color fg: "#d7dde8"

    function focusInput() { input.forceActiveFocus() }
    function scrollToEnd() { flick.contentY = Math.max(0, flick.contentHeight - flick.height) }
    onTerminalChanged: Qt.callLater(scrollToEnd)

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.margins: 10
        clip: true
        contentWidth: width
        contentHeight: content.height
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { }

        Column {
            id: content
            width: flick.width
            TextEdit {
                id: scrollback
                width: parent.width
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                textFormat: TextEdit.PlainText
                font.family: Theme.mono
                font.pixelSize: 11
                color: root.fg
                selectionColor: Theme.accent
                // Drop the trailing newline so the prompt follows the output directly.
                text: {
                    const t = root.terminal ? root.terminal.text : ""
                    return t.endsWith("\n") ? t.slice(0, -1) : t
                }
                visible: text !== ""
                onTextChanged: Qt.callLater(root.scrollToEnd)
            }
            Row {
                width: parent.width
                Text {
                    id: promptText
                    text: root.terminal && !root.terminal.busy ? root.terminal.prompt : ""
                    font: scrollback.font
                    color: root.fg
                }
                TextInput {
                    id: input
                    width: parent.width - promptText.width
                    font: scrollback.font
                    color: root.fg
                    selectionColor: Theme.accent
                    selectByMouse: true
                    activeFocusOnTab: false
                    cursorDelegate: Rectangle {
                        width: 7; color: root.fg; opacity: input.activeFocus ? 0.8 : 0.25
                        visible: !(root.terminal && root.terminal.busy)
                    }
                    Keys.onPressed: event => {
                        const term = root.terminal
                        if (!term)
                            return
                        if (event.key === Qt.Key_C && (event.modifiers & Qt.ControlModifier)) {
                            term.interrupt()
                            event.accepted = true
                            return
                        }
                        if (term.busy) {
                            event.accepted = true // nothing may be typed while a command runs
                            return
                        }
                        switch (event.key) {
                        case Qt.Key_Return:
                        case Qt.Key_Enter:
                            term.submit(input.text)
                            input.text = ""
                            event.accepted = true
                            break
                        case Qt.Key_Up:
                            input.text = term.historyPrev()
                            event.accepted = true
                            break
                        case Qt.Key_Down:
                            input.text = term.historyNext()
                            event.accepted = true
                            break
                        case Qt.Key_Tab:
                            input.text = term.complete(input.text)
                            event.accepted = true
                            break
                        case Qt.Key_Question:
                            if (term.ios) {
                                term.help(input.text)
                                event.accepted = true
                            }
                            break
                        }
                    }
                }
            }
        }
    }
    MouseArea {
        anchors.fill: parent
        z: -1
        onClicked: input.forceActiveFocus()
    }
    TapHandler { onTapped: input.forceActiveFocus() }
}
