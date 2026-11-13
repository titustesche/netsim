import QtQuick
import QtQuick.Controls.Basic

// The topology workspace: pan/zoom, devices, cables and animated packets.
Item {
    id: root
    required property var app
    clip: true

    property real zoom: 1.0
    property real panX: 0
    property real panY: 0
    property point hover: Qt.point(0, 0) // cursor in world coordinates
    property int liveMarkers: 0
    readonly property var selectedLink: {
        const links = topology.links
        for (let i = 0; i < links.length; ++i)
            if (links[i].linkId === app.selectedLinkId)
                return links[i]
        return null
    }

    function toWorld(px, py) { return Qt.point((px - panX) / zoom, (py - panY) / zoom) }
    function sceneToWorld(scenePos) {
        const local = mapFromItem(null, scenePos.x, scenePos.y)
        return toWorld(local.x, local.y)
    }
    function containsScene(scenePos) {
        const local = mapFromItem(null, scenePos.x, scenePos.y)
        return local.x >= 0 && local.y >= 0 && local.x <= width && local.y <= height
    }
    function zoomAt(px, py, factor) {
        const next = Math.max(0.4, Math.min(2.5, zoom * factor))
        panX = px - (px - panX) * next / zoom
        panY = py - (py - panY) * next / zoom
        zoom = next
    }
    function deviceItem(id) {
        for (let i = 0; i < deviceRepeater.count; ++i) {
            const item = deviceRepeater.itemAt(i)
            if (item && item.deviceId === id)
                return item
        }
        return null
    }
    function pulseDevice(id) {
        const item = deviceItem(id)
        if (item)
            item.pulse()
    }

    Rectangle { anchors.fill: parent; color: Theme.canvas }

    // Dot grid
    Canvas {
        id: grid
        anchors.fill: parent
        property color dot: Theme.grid
        onDotChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            let step = 28 * root.zoom
            while (step < 16)
                step *= 2
            ctx.fillStyle = dot
            const ox = ((root.panX % step) + step) % step
            const oy = ((root.panY % step) + step) % step
            for (let x = ox; x < width; x += step)
                for (let y = oy; y < height; y += step)
                    ctx.fillRect(x - 1, y - 1, 2, 2)
        }
        Connections {
            target: root
            function onZoomChanged() { grid.requestPaint() }
            function onPanXChanged() { grid.requestPaint() }
            function onPanYChanged() { grid.requestPaint() }
        }
    }

    // Background: click to place/deselect, drag to pan
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
        cursorShape: root.app.tool === "place" ? Qt.CrossCursor : pressed && moved ? Qt.ClosedHandCursor : Qt.ArrowCursor
        property point last
        property bool moved: false
        onPressed: mouse => {
            root.forceActiveFocus() // commits any field being edited; keys now go to shortcuts
            last = Qt.point(mouse.x, mouse.y)
            moved = false
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            if (!moved && Math.hypot(mouse.x - last.x, mouse.y - last.y) < 4)
                return
            moved = true
            root.panX += mouse.x - last.x
            root.panY += mouse.y - last.y
            last = Qt.point(mouse.x, mouse.y)
        }
        onReleased: mouse => {
            if (!moved && mouse.button === Qt.LeftButton)
                root.app.canvasClicked(root.toWorld(mouse.x, mouse.y))
            else if (!moved)
                root.app.tool = "select"
        }
    }
    HoverHandler {
        onPointChanged: root.hover = root.toWorld(point.position.x, point.position.y)
    }
    // Scrolling pans, Ctrl+scroll zooms, a mouse wheel notch zooms.
    //
    // Telling a touchpad from a mouse wheel cannot rely on the device type alone:
    //  - macOS touchpads send pixel deltas, but slow movement also produces events whose
    //    pixel delta rounds to zero (only a tiny angle delta), and gesture begin/end
    //    events with no delta at all;
    //  - Windows precision touchpads send no pixel deltas, only small angle deltas;
    //  - a mouse wheel sends whole notches: vertical angle deltas in multiples of 120.
    // Anything that is not clearly a wheel notch must never zoom.
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        property double lastPixelScroll: 0 // time of the last event that carried pixel deltas

        onWheel: event => {
            const px = event.pixelDelta
            const angle = event.angleDelta
            const hasPixels = px.x !== 0 || px.y !== 0
            if (!hasPixels && angle.x === 0 && angle.y === 0)
                return

            if (event.modifiers & Qt.ControlModifier) {
                // Proportional, so a touchpad (or a Windows pinch, which arrives as
                // Ctrl+scroll) zooms smoothly and a wheel notch is about 20%.
                const amount = hasPixels ? px.y * 0.005 : angle.y * 0.0015
                root.zoomAt(event.x, event.y, Math.exp(amount))
                return
            }
            if (hasPixels) {
                lastPixelScroll = Date.now()
                root.panX += px.x
                root.panY += px.y
                return
            }
            // Angle-only event. During a pixel-precise scroll these are sub-pixel leftovers.
            if (Date.now() - lastPixelScroll < 500)
                return
            const wheelNotch = angle.x === 0 && angle.y % 120 === 0
            if (wheelNotch) {
                root.zoomAt(event.x, event.y, Math.pow(1.1, angle.y / 120))
            } else {
                root.panX += angle.x * 0.4
                root.panY += angle.y * 0.4
            }
        }
    }
    PinchHandler {
        target: null
        property real last: 1
        onActiveChanged: last = 1
        onScaleChanged: {
            root.zoomAt(centroid.position.x, centroid.position.y, activeScale / last)
            last = activeScale
        }
    }

    Item {
        id: worldLayer
        x: root.panX
        y: root.panY
        scale: root.zoom
        transformOrigin: Item.TopLeft

        Repeater {
            model: topology.links
            LinkItem {
                required property var modelData
                link: modelData
                app: root.app
            }
        }

        // Rubber band while cabling
        Rectangle {
            readonly property var from: root.app.cableFromId >= 0 ? topology.device(root.app.cableFromId) : null
            visible: from !== null
            x: from ? from.x : 0
            y: (from ? from.y : 0) - 1
            width: from ? Math.hypot(root.hover.x - from.x, root.hover.y - from.y) : 0
            height: 2
            color: Theme.accent
            opacity: 0.7
            transformOrigin: Item.Left
            rotation: from ? Math.atan2(root.hover.y - from.y, root.hover.x - from.x) * 180 / Math.PI : 0
            antialiasing: true
        }

        Repeater {
            id: deviceRepeater
            model: topology.devices
            DeviceItem {
                required property var modelData
                device: modelData
                app: root.app
                world: worldLayer
            }
        }

        Item { id: markers }
    }

    Component { id: markerComponent; PacketMarker { } }

    Connections {
        target: simulation
        function onPacketMoved(linkId, fromDeviceId, kind, traceId) {
            if (root.liveMarkers >= 200)
                return // a broadcast storm must not flood the scene
            const links = topology.links
            for (let i = 0; i < links.length; ++i) {
                const l = links[i]
                if (l.linkId !== linkId)
                    continue
                const from = topology.device(fromDeviceId)
                const to = topology.device(l.a === fromDeviceId ? l.b : l.a)
                if (!from || !to)
                    return
                const marker = markerComponent.createObject(markers, {
                    fromX: from.x, fromY: from.y, toX: to.x, toY: to.y, kind: kind,
                    duration: Math.round(350 / Math.max(0.5, simulation.speed))
                })
                root.liveMarkers++
                marker.Component.destruction.connect(() => root.liveMarkers--)
                return
            }
        }
        function onPacketDropped(deviceId, reason) {
            // Hosts ignoring a flooded frame is normal behaviour, not worth an alarm.
            if (reason === "ARP for another host" || reason === "not for this device")
                return
            const item = root.deviceItem(deviceId)
            if (item)
                item.flashDrop()
        }
    }

    // Empty state
    Column {
        anchors.centerIn: parent
        visible: topology.devices.length === 0
        spacing: 8
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Start building your network"
            color: Theme.text
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            horizontalAlignment: Text.AlignHCenter
            text: "Pick a PC, switch or router on the left, then click here to place it.\nUse the Cable tool (C) to connect two devices. Click a device to configure it."
            color: Theme.textMuted
            font.pixelSize: Theme.fontSize
            lineHeight: 1.3
        }
    }

    // Tool hint
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 14
        visible: hintText.text !== ""
        width: hintText.implicitWidth + 24
        height: 30
        radius: 15
        color: Theme.surface
        border.color: Theme.border
        border.width: 1
        Text {
            id: hintText
            anchors.centerIn: parent
            color: Theme.text
            font.pixelSize: 12
            text: root.app.tool === "cable"
                  ? (root.app.cableFromId >= 0 ? "Now click the device to connect to — Esc to cancel" : "Click the first device to cable")
                  : root.app.tool === "place" ? "Click on the canvas to place the device — Esc to cancel" : ""
        }
    }

    // Selected cable: port pickers
    Rectangle {
        id: cableBar
        visible: root.selectedLink !== null
        anchors.horizontalCenter: parent.horizontalCenter
        y: 12
        width: cableRow.implicitWidth + 24
        height: 44
        radius: Theme.radius + 2
        color: Theme.surface
        border.color: Theme.border
        border.width: 1

        component PortPicker: ComboBox {
            id: picker
            property int deviceId: -1
            property string current: ""
            implicitWidth: 170
            implicitHeight: 30
            font.pixelSize: 12
            model: deviceId >= 0 ? [current].concat(topology.freePorts(deviceId)) : []
            currentIndex: 0
            onActivated: index => {
                if (index === 0)
                    return
                const error = topology.setLinkPort(root.app.selectedLinkId, deviceId, textAt(index))
                if (error !== "")
                    root.app.toast(error)
                else
                    root.app.selectLinkBetween(root.selectedLinkA, root.selectedLinkB)
            }
        }
        Row {
            id: cableRow
            anchors.centerIn: parent
            spacing: 8
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.selectedLink && topology.device(root.selectedLink.a) ? topology.device(root.selectedLink.a).hostname : ""
                color: Theme.text; font.pixelSize: 12; font.weight: Font.Medium
            }
            PortPicker { deviceId: root.selectedLink ? root.selectedLink.a : -1; current: root.selectedLink ? root.selectedLink.aName : "" }
            Text { anchors.verticalCenter: parent.verticalCenter; text: "⟷"; color: Theme.textMuted; font.pixelSize: 16 }
            PortPicker { deviceId: root.selectedLink ? root.selectedLink.b : -1; current: root.selectedLink ? root.selectedLink.bName : "" }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.selectedLink && topology.device(root.selectedLink.b) ? topology.device(root.selectedLink.b).hostname : ""
                color: Theme.text; font.pixelSize: 12; font.weight: Font.Medium
            }
            ComboBox {
                id: cablePicker
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 190
                implicitHeight: 30
                font.pixelSize: 12
                model: topology.cableTypes
                textRole: "name"
                valueRole: "id"
                // Shows the cable actually fitted; "Automatic" is an action, not a state.
                currentIndex: {
                    const cable = root.selectedLink ? root.selectedLink.cable : ""
                    for (let i = 0; i < topology.cableTypes.length; ++i)
                        if (topology.cableTypes[i].id === cable)
                            return i
                    return 0
                }
                onActivated: index => {
                    const error = topology.setLinkCable(root.app.selectedLinkId, valueAt(index))
                    if (error !== "")
                        root.app.toast(error)
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.selectedLink !== null && !root.selectedLink.cableOk
                text: root.selectedLink ? "⚠ wrong cable — needs " + root.selectedLink.cableNeeded : ""
                color: Theme.warn; font.pixelSize: 12; font.weight: Font.Medium
            }
            Btn { anchors.verticalCenter: parent.verticalCenter; text: "Remove cable"; onClicked: root.app.deleteSelection() }
        }
    }
    // Remembered so the cable stays selected after its id changes when a port is moved.
    property int selectedLinkA: selectedLink ? selectedLink.a : selectedLinkA
    property int selectedLinkB: selectedLink ? selectedLink.b : selectedLinkB

    // Zoom controls
    Row {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 12
        spacing: 4
        Btn { text: "−"; width: 30; onClicked: root.zoomAt(root.width / 2, root.height / 2, 1 / 1.2) }
        Btn { text: Math.round(root.zoom * 100) + "%"; width: 56; tip: "Reset zoom"; onClicked: root.zoomAt(root.width / 2, root.height / 2, 1 / root.zoom) }
        Btn { text: "+"; width: 30; onClicked: root.zoomAt(root.width / 2, root.height / 2, 1.2) }
    }
}
