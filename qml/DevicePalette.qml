import QtQuick
import QtQuick.Layouts

// Tool and device palette. Click a device then click the canvas, or drag it onto the canvas.
Rectangle {
    id: root
    required property var app
    width: 84
    color: Theme.surface

    // Emitted while a device is dragged out of the palette (scene coordinates).
    signal dragMoved(string kind, point scenePos)
    signal dragDropped(string kind, point scenePos)
    signal dragCancelled()

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }

    component ToolEntry: Rectangle {
        id: entry
        property string tool
        property string label
        property string hint
        property bool draggable: false
        default property alias content: holder.data

        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 9
        implicitHeight: 66
        radius: Theme.radius
        color: root.app.tool === tool ? Qt.alpha(Theme.accent, 0.18) : area.containsMouse ? Theme.surfaceAlt : "transparent"
        border.width: root.app.tool === tool ? 1 : 0
        border.color: Theme.accent

        Item { id: holder; width: 36; height: 36; anchors.horizontalCenter: parent.horizontalCenter; y: 7 }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 6
            text: entry.label
            color: Theme.text
            font.pixelSize: Theme.smallFont
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            property bool dragging: false
            property point start
            onPressed: mouse => { start = Qt.point(mouse.x, mouse.y); dragging = false }
            onPositionChanged: mouse => {
                if (!pressed || !entry.draggable)
                    return
                if (!dragging && Math.hypot(mouse.x - start.x, mouse.y - start.y) > 6)
                    dragging = true
                if (dragging)
                    root.dragMoved(entry.tool, mapToItem(null, mouse.x, mouse.y))
            }
            onReleased: mouse => {
                if (dragging) {
                    dragging = false
                    root.dragDropped(entry.tool, mapToItem(null, mouse.x, mouse.y))
                } else {
                    root.app.tool = root.app.tool === entry.tool ? "select" : entry.tool
                }
            }
            onCanceled: { dragging = false; root.dragCancelled() }
        }
        Text {
            visible: area.containsMouse && !area.pressed
            parent: root
            x: root.width + 6
            y: entry.y + column.y + 20
            z: 10
            text: entry.hint
            color: Theme.text
            font.pixelSize: Theme.smallFont
            padding: 6
            Rectangle { z: -1; anchors.fill: parent; radius: 4; color: Theme.surface; border.color: Theme.border; border.width: 1 }
        }
    }

    ColumnLayout {
        id: column
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: 10
        spacing: 4

        ToolEntry {
            tool: "select"; label: "Select"; hint: "Select and move devices (Esc)"
            Text { anchors.centerIn: parent; text: "↖"; font.pixelSize: 24; color: Theme.text }
        }
        ToolEntry {
            tool: "cable"; label: "Cable"; hint: "Click one device, then another, to connect them (C)"
            Rectangle {
                anchors.centerIn: parent; width: 30; height: 2.5; radius: 1; rotation: -35; color: Theme.text
                Rectangle { width: 8; height: 8; radius: 4; color: Theme.ok; anchors.verticalCenter: parent.verticalCenter; x: -4 }
                Rectangle { width: 8; height: 8; radius: 4; color: Theme.ok; anchors.verticalCenter: parent.verticalCenter; x: parent.width - 4 }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.margins: 10; height: 1; color: Theme.border }

        ToolEntry {
            tool: "pc"; label: "PC"; hint: "End device with a terminal — click, then click the canvas (or drag)"; draggable: true
            DeviceIcon { anchors.fill: parent; kind: "pc" }
        }
        ToolEntry {
            tool: "switch"; label: "Switch"; hint: "Layer 2 switch, 26 ports"; draggable: true
            DeviceIcon { anchors.fill: parent; kind: "switch" }
        }
        ToolEntry {
            tool: "router"; label: "Router"; hint: "Router with 4 interfaces and static routing"; draggable: true
            DeviceIcon { anchors.fill: parent; kind: "router" }
        }
    }
}
