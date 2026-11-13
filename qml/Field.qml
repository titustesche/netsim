import QtQuick
import QtQuick.Controls.Basic

// Themed single-line text input.
TextField {
    id: control
    property bool invalid: false
    property bool monospace: true

    font.pixelSize: Theme.fontSize
    font.family: monospace ? Theme.mono : Qt.application.font.family
    color: Theme.text
    placeholderTextColor: Theme.textMuted
    selectionColor: Theme.accent
    selectedTextColor: Theme.accentText
    selectByMouse: true
    implicitHeight: 30
    leftPadding: 8
    rightPadding: 8
    // Tabbing into a field replaces its content, as in a form.
    onActiveFocusChanged: if (activeFocus && (focusReason === Qt.TabFocusReason || focusReason === Qt.BacktabFocusReason)) selectAll()

    background: Rectangle {
        radius: Theme.radius
        color: Theme.surfaceAlt
        border.width: 1
        border.color: control.invalid ? Theme.bad : control.activeFocus ? Theme.accent : Theme.border
    }
}
