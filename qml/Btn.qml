import QtQuick
import QtQuick.Controls.Basic

// Flat themed button. `checked` highlights it (used for tools and segmented controls).
Button {
    id: control
    property bool primary: false
    property color tint: Theme.accent
    property string tip: ""
    property bool borderless: false

    font.pixelSize: Theme.fontSize
    padding: 6
    leftPadding: 10
    rightPadding: 10
    implicitHeight: 30
    focusPolicy: Qt.NoFocus

    contentItem: Text {
        text: control.text
        font: control.font
        color: !control.enabled ? Theme.textMuted
               : (control.checked || control.primary) ? Theme.accentText : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: Theme.radius
        color: (control.checked || control.primary) ? control.tint
               : control.down ? Theme.border
               : control.hovered ? Theme.surfaceAlt : "transparent"
        border.width: (control.checked || control.primary || control.borderless) ? 0 : 1
        border.color: Theme.border
        opacity: control.enabled ? 1 : 0.5
    }
    ToolTip.visible: tip !== "" && hovered
    ToolTip.delay: 600
    ToolTip.text: tip
}
