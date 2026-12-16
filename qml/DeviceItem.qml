import QtQuick

// A device on the canvas. Positioned by its centre in world coordinates.
Item {
    id: root
    required property var device
    required property var app
    required property Item world

    readonly property int deviceId: device ? device.deviceId : -1
    readonly property bool selected: app.selectedDevices.includes(deviceId)
    readonly property bool cableSource: app.cableFromId === deviceId

    x: device ? device.x : 0
    y: device ? device.y : 0
    z: selected ? 2 : 1

    function flashDrop() { dropAnim.restart() }
    function pulse() { pulseAnim.restart() }

    Rectangle {
        id: halo
        anchors.centerIn: parent
        width: 76; height: 76; radius: 14
        color: root.selected || root.cableSource ? Qt.alpha(Theme.accent, 0.14) : area.containsMouse ? Qt.alpha(Theme.text, 0.06) : "transparent"
        border.width: root.selected || root.cableSource ? 1.5 : 0
        border.color: Theme.accent
    }
    Rectangle {
        id: pulseRing
        anchors.centerIn: parent
        width: 76; height: 76; radius: 38
        color: "transparent"
        border.color: Theme.accent
        border.width: 2
        opacity: 0
        ParallelAnimation {
            id: pulseAnim
            NumberAnimation { target: pulseRing; property: "scale"; from: 0.7; to: 1.5; duration: 500; easing.type: Easing.OutCubic }
            NumberAnimation { target: pulseRing; property: "opacity"; from: 0.9; to: 0; duration: 500 }
        }
    }
    // Opaque backing so cables end at the icon instead of showing through it.
    Rectangle {
        anchors.centerIn: parent
        readonly property string icon: root.device ? root.device.icon : "pc"
        readonly property bool flat: icon === "switch" || icon === "l3switch" || icon === "hub"
        width: icon === "router" ? 44 : icon === "server" ? 30 : 50
        height: icon === "router" ? 44 : flat ? 24 : icon === "accesspoint" ? 16 : 40
        y: icon === "accesspoint" ? 6 : 0
        radius: icon === "router" ? 22 : 4
        // Matches what is behind the icon: plain canvas, or canvas under the selection halo.
        color: root.selected || root.cableSource ? Qt.tint(Theme.canvas, Qt.alpha(Theme.accent, 0.14)) : Theme.canvas
    }
    DeviceIcon {
        anchors.centerIn: parent
        width: 52; height: 52
        kind: root.device ? root.device.icon : "pc"
    }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 34
        text: root.device ? root.device.name : ""
        color: Theme.text
        font.pixelSize: 12
        font.weight: Font.Medium
        Rectangle { z: -1; anchors.fill: parent; anchors.margins: -3; radius: 4; color: Qt.alpha(Theme.canvas, 0.85) }
    }
    Text {
        id: dropMark
        anchors.centerIn: parent
        text: "✕"
        color: Theme.bad
        font.pixelSize: 34
        font.bold: true
        opacity: 0
        SequentialAnimation {
            id: dropAnim
            NumberAnimation { target: dropMark; property: "opacity"; to: 1; duration: 80 }
            PauseAnimation { duration: 400 }
            NumberAnimation { target: dropMark; property: "opacity"; to: 0; duration: 250 }
        }
    }

    MouseArea {
        id: area
        anchors.centerIn: parent
        width: 76; height: 84
        hoverEnabled: true
        preventStealing: true
        cursorShape: root.app.tool === "cable" ? Qt.CrossCursor : Qt.PointingHandCursor
        property point press // world coordinates
        property bool moved: false
        // Cable tool: a press here dragged more than 6 px pulls a cable out of this device.
        property point pressScene
        property bool cabling: false

        onPressed: mouse => {
            root.world.forceActiveFocus() // commits any field being edited
            press = mapToItem(root.world, mouse.x, mouse.y)
            pressScene = mapToItem(null, mouse.x, mouse.y)
            moved = false
            cabling = false
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            if (root.app.tool === "cable") {
                if (!cabling) {
                    const s = mapToItem(null, mouse.x, mouse.y)
                    if (Math.hypot(s.x - pressScene.x, s.y - pressScene.y) <= 6)
                        return
                    cabling = true
                    root.app.startCableDrag(root.deviceId)
                }
                root.app.cableDragMoved(mapToItem(root.world, mouse.x, mouse.y))
                return
            }
            const p = mapToItem(root.world, mouse.x, mouse.y)
            if (!moved) {
                if (Math.hypot(p.x - press.x, p.y - press.y) < 4)
                    return
                moved = true
                // Dragging one of several selected things moves them all together.
                const set = root.app.dragSet(root.deviceId, -1)
                root.app.beginDrag(set.devices, set.annotations)
            }
            root.app.dragTo(p.x - press.x, p.y - press.y)
        }
        onReleased: mouse => {
            if (cabling) {
                cabling = false
                root.app.cableDragReleased(mapToItem(null, mouse.x, mouse.y))
            } else if (moved) {
                moved = false
                root.app.endDrag()
            } else {
                root.app.deviceClicked(root.deviceId, mouse.modifiers & Qt.ShiftModifier)
            }
        }
        onCanceled: {
            if (cabling)
                root.app.cableFromId = -1
            cabling = false
            if (moved)
                root.app.endDrag()
            moved = false
        }
    }
}
