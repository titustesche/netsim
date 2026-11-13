import QtQuick
import QtQuick.Controls.Basic

// Lists likely configuration mistakes; clicking one selects the device concerned.
Popup {
    id: root
    required property var app
    width: 440
    padding: 8
    background: Rectangle { radius: Theme.radius + 2; color: Theme.surface; border.color: Theme.border; border.width: 1 }

    contentItem: Column {
        spacing: 2
        Text {
            text: "These do not block anything — they point at settings that usually cause failed pings."
            width: parent.width; wrapMode: Text.WordWrap
            color: Theme.textMuted; font.pixelSize: Theme.smallFont; padding: 6
        }
        Repeater {
            model: topology.diagnostics
            Rectangle {
                required property var modelData
                width: parent.width
                height: msg.implicitHeight + 14
                radius: Theme.radius
                color: hover.containsMouse ? Theme.surfaceAlt : "transparent"
                Text {
                    id: msg
                    anchors.verticalCenter: parent.verticalCenter
                    x: 8; width: parent.width - 16
                    textFormat: Text.StyledText
                    text: "<b>" + modelData.device + "</b>  " + modelData.message
                    color: Theme.text; font.pixelSize: 12; wrapMode: Text.WordWrap
                }
                MouseArea {
                    id: hover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { root.app.selectDevice(modelData.deviceId); root.close() }
                }
            }
        }
    }
}
