import QtQuick
import QtQuick.Controls

// Small popup that captures the next key press as a device model's shortcut.
// Refused keys (reserved, already taken, not a single key) are explained inline;
// Esc cancels.
Popup {
    id: root
    // Catalog id the next key is assigned to.
    property string model: ""
    property string modelName: ""
    // Why the last key was refused ("" = none yet).
    property string error: ""

    function start(modelId, name) {
        model = modelId
        modelName = name || modelId
        error = ""
        open()
    }

    // Portable key text ("R", "Shift+R", "3", "F5") for a key event; "" for a lone modifier.
    function keyText(event) {
        const k = event.key
        if (k === Qt.Key_Shift || k === Qt.Key_Control || k === Qt.Key_Alt || k === Qt.Key_Meta
                || k === Qt.Key_AltGr || k === Qt.Key_CapsLock || k === 0 || k === Qt.Key_unknown)
            return ""
        let name = ""
        if (k >= Qt.Key_A && k <= Qt.Key_Z)
            name = String.fromCharCode(k)
        else if (k >= Qt.Key_0 && k <= Qt.Key_9)
            name = String.fromCharCode(k)
        else if (k >= Qt.Key_F1 && k <= Qt.Key_F35)
            name = "F" + (k - Qt.Key_F1 + 1)
        else if (k === Qt.Key_Delete)
            name = "Del"
        else if (k === Qt.Key_Backspace)
            name = "Backspace"
        else
            name = event.text !== "" ? event.text : "?"
        // Ctrl/Alt/Meta make a key reserved: keep them so the refusal names the combination.
        const m = event.modifiers
        let prefix = ""
        if (m & Qt.ControlModifier) prefix += "Ctrl+"
        if (m & Qt.AltModifier) prefix += "Alt+"
        if (m & Qt.MetaModifier) prefix += "Meta+"
        if (m & Qt.ShiftModifier) prefix += "Shift+"
        return prefix + name
    }

    function capture(event) {
        event.accepted = true
        if (event.key === Qt.Key_Escape) {
            close()
            return
        }
        const key = keyText(event)
        if (key === "")
            return // a modifier on its own: wait for the key
        const k = event.key
        const usable = (k >= Qt.Key_A && k <= Qt.Key_Z) || (k >= Qt.Key_0 && k <= Qt.Key_9)
                       || (k >= Qt.Key_F1 && k <= Qt.Key_F35)
        if (!usable && !uiSettings.isReservedKey(key)) {
            error = (event.modifiers & Qt.ShiftModifier) && /^[^A-Za-z0-9\s]$/.test(event.text) // Shift+digit arrives as a symbol
                    ? "Shift with a digit types a symbol; use a letter, a digit, an F-key, or Shift with a letter or F-key"
                    : key + " cannot be used: use a letter, a digit or an F-key, optionally with Shift"
            return
        }
        const refused = uiSettings.assignShortcut(key, model)
        if (refused !== "") {
            error = refused
            return
        }
        close()
    }

    anchors.centerIn: Overlay.overlay
    width: 340
    modal: true
    focus: true
    padding: 16
    closePolicy: Popup.CloseOnPressOutside // Esc is handled by `capture` (it must not reach the window)
    onOpened: catcher.forceActiveFocus()

    background: Rectangle {
        radius: Theme.radius + 2
        color: Theme.surface
        border.color: Theme.border
        border.width: 1
    }

    contentItem: Column {
        spacing: 8
        Text {
            width: parent.width
            elide: Text.ElideRight
            text: "Shortcut for " + root.modelName
            color: Theme.text
            font.pixelSize: Theme.fontSize + 1
            font.weight: Font.DemiBold
        }
        Rectangle {
            id: keyBox
            width: parent.width
            height: 44
            radius: Theme.radius
            color: Theme.surfaceAlt
            border.width: 1
            border.color: root.error !== "" ? Theme.bad : Theme.accent
            Text {
                anchors.centerIn: parent
                text: "Press a key…"
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
            }
            // Receives the key press. Accepting the override keeps window shortcuts
            // (tools, device keys, Esc) from firing instead.
            Item {
                id: catcher
                anchors.fill: parent
                focus: true
                Keys.onShortcutOverride: event => event.accepted = true
                Keys.onPressed: event => root.capture(event)
            }
        }
        Text {
            width: parent.width
            visible: root.error !== ""
            wrapMode: Text.WordWrap
            text: root.error
            color: Theme.bad
            font.pixelSize: Theme.smallFont
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "A letter, a digit or an F-key, optionally with Shift. Esc cancels."
            color: Theme.textMuted
            font.pixelSize: Theme.smallFont
        }
        Row {
            anchors.right: parent.right
            spacing: 6
            Btn {
                text: "Remove shortcut"
                visible: { uiSettings.shortcuts; return uiSettings.shortcutFor(root.model) !== "" }
                onClicked: { uiSettings.clearShortcut(root.model); root.close() }
            }
            Btn { text: "Cancel"; onClicked: root.close() }
        }
    }
}
