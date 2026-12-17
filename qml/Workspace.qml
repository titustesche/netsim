import QtQuick
import QtQuick.Controls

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
    // Width on the left that an overlay covers (the device flyout): centred bars keep clear of it.
    property real leftInset: 0
    readonly property var selectedLink: {
        const links = topology.links
        for (let i = 0; i < links.length; ++i)
            if (links[i].linkId === app.selectedLinkId)
                return links[i]
        return null
    }

    function toWorld(px, py) { return Qt.point((px - panX) / zoom, (py - panY) / zoom) }
    function fromWorld(p) { return Qt.point(p.x * zoom + panX, p.y * zoom + panY) }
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
    // Centres the network in the view, zooming out if it does not fit.
    function fitToContent() {
        let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity
        for (const d of topology.devices) {
            minX = Math.min(minX, d.x - 60); maxX = Math.max(maxX, d.x + 60)
            minY = Math.min(minY, d.y - 50); maxY = Math.max(maxY, d.y + 70)
        }
        for (const a of topology.annotations) {
            minX = Math.min(minX, a.x); maxX = Math.max(maxX, a.x + Math.max(a.width, 80))
            minY = Math.min(minY, a.y); maxY = Math.max(maxY, a.y + Math.max(a.height, 24))
        }
        if (minX === Infinity || width <= 0 || height <= 0)
            return
        const margin = 60
        const fit = Math.min((width - 2 * margin) / (maxX - minX), (height - 2 * margin) / (maxY - minY))
        zoom = Math.max(0.4, Math.min(1.0, fit))
        panX = width / 2 - (minX + maxX) / 2 * zoom
        panY = height / 2 - (minY + maxY) / 2 * zoom
    }
    // The device whose click area (see DeviceItem) holds a world point, nearest first; -1 if none.
    function deviceAt(p) {
        let best = -1, bestDistance = Infinity
        for (const d of topology.devices) {
            const dx = Math.abs(p.x - d.x), dy = Math.abs(p.y - d.y)
            if (dx <= 38 && dy <= 42 && Math.hypot(dx, dy) < bestDistance) {
                best = d.deviceId
                bestDistance = Math.hypot(dx, dy)
            }
        }
        return best
    }
    // End of the cable being drawn: pinned to the quick-add spot while that list is open.
    property var pinnedCableEnd: null
    readonly property point cableEnd: pinnedCableEnd ? pinnedCableEnd : hover
    function deviceItem(id) {
        for (let i = 0; i < deviceRepeater.count; ++i) {
            const item = deviceRepeater.itemAt(i)
            if (item && item.deviceId === id)
                return item
        }
        return null
    }
    // Rectangles used for alignment snapping, in world coordinates. A device is the 76x76
    // halo around its centre; an annotation is its item, so a text has its label's size.
    function deviceRect(d) { return Qt.rect(d.x - 38, d.y - 38, 76, 76) }
    function annotationItem(id) {
        for (let i = 0; i < annotationRepeater.count; ++i) {
            const item = annotationRepeater.itemAt(i)
            if (item && item.annotationId === id)
                return item
        }
        return null
    }
    function annotationRect(id) {
        const item = annotationItem(id)
        return item ? Qt.rect(item.x, item.y, item.width, item.height) : null
    }
    // Every device and annotation except the given ids: [{x, y, width, height, box}].
    function snapTargets(excludeDevices, excludeAnnotations) {
        const targets = []
        for (const d of topology.devices) {
            if (!excludeDevices.includes(d.deviceId))
                targets.push({ x: d.x - 38, y: d.y - 38, width: 76, height: 76, box: false })
        }
        for (let i = 0; i < annotationRepeater.count; ++i) {
            const item = annotationRepeater.itemAt(i)
            if (item && !excludeAnnotations.includes(item.annotationId))
                targets.push({ x: item.x, y: item.y, width: item.width, height: item.height, box: item.isBox })
        }
        return targets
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

    // Background. What a left-drag does depends on the tool:
    //   select: rubber band   pan: move the view   box: draw a box
    // The right or middle button always pans, and a plain click places / deselects.
    MouseArea {
        id: background
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
        cursorShape: (root.app.tool === "place" || root.app.tool === "box") ? Qt.CrossCursor
                   : root.app.tool === "text" ? Qt.IBeamCursor
                   : root.app.tool === "pan" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
                   : mode === "pan" ? Qt.ClosedHandCursor : Qt.ArrowCursor
        property point start
        property point last
        property bool moved: false
        property string mode: ""   // "", "pan", "band", "box" while dragging
        // Box tool: the box being drawn in world coordinates (snapped), and the snap targets.
        property rect boxRect
        property var boxTargets: []

        onPressed: mouse => {
            root.forceActiveFocus() // commits any field being edited; keys now go to shortcuts
            start = last = Qt.point(mouse.x, mouse.y)
            moved = false
            mode = ""
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            if (!moved) {
                if (Math.hypot(mouse.x - start.x, mouse.y - start.y) < 4)
                    return
                moved = true
                const left = pressedButtons & Qt.LeftButton
                mode = !left || root.app.tool === "pan" ? "pan"
                     : root.app.tool === "select" ? "band"
                     : root.app.tool === "box" ? "box" : "pan"
                if (mode === "box")
                    boxTargets = root.snapTargets([], [])
            }
            if (mode === "pan") {
                root.panX += mouse.x - last.x
                root.panY += mouse.y - last.y
            } else if (mode === "box") {
                // The corner under the pointer snaps; the press corner stays.
                const a = root.toWorld(Math.min(start.x, mouse.x), Math.min(start.y, mouse.y))
                const b = root.toWorld(Math.max(start.x, mouse.x), Math.max(start.y, mouse.y))
                const left = mouse.x < start.x, top = mouse.y < start.y
                boxRect = root.app.snapResize(Qt.rect(a.x, a.y, b.x - a.x, b.y - a.y),
                                              left, !left, top, !top, boxTargets)
                const p = root.fromWorld(Qt.point(boxRect.x, boxRect.y))
                band.x = p.x
                band.y = p.y
                band.width = boxRect.width * root.zoom
                band.height = boxRect.height * root.zoom
            } else {
                band.x = Math.min(start.x, mouse.x)
                band.y = Math.min(start.y, mouse.y)
                band.width = Math.abs(mouse.x - start.x)
                band.height = Math.abs(mouse.y - start.y)
            }
            last = Qt.point(mouse.x, mouse.y)
        }
        onReleased: mouse => {
            const dragMode = mode
            mode = ""
            if (dragMode === "box") {
                boxTargets = []
                root.app.endDrag() // clears the guides
            }
            if (!moved) {
                if (mouse.button !== Qt.LeftButton)
                    root.app.tool = "select"
                else if (root.app.tool === "box")
                    root.createBox(root.toWorld(mouse.x - 120, mouse.y - 80), root.toWorld(mouse.x + 120, mouse.y + 80))
                else
                    root.app.canvasClicked(root.toWorld(mouse.x, mouse.y))
                return
            }
            const a = root.toWorld(band.x, band.y)
            const b = root.toWorld(band.x + band.width, band.y + band.height)
            if (dragMode === "band")
                root.selectInRect(a, b, mouse.modifiers & Qt.ShiftModifier)
            else if (dragMode === "box")
                root.createBox(Qt.point(boxRect.x, boxRect.y),
                               Qt.point(boxRect.x + boxRect.width, boxRect.y + boxRect.height))
        }
        onCanceled: {
            if (mode === "box") {
                boxTargets = []
                root.app.endDrag()
            }
            mode = ""
        }
    }
    // Rubber band (selection) or the outline of a box being drawn.
    Rectangle {
        id: band
        visible: background.mode === "band" || background.mode === "box"
        z: 20
        color: Qt.alpha(background.mode === "box" ? root.app.annotationColor : Theme.accent, 0.12)
        border.color: background.mode === "box" ? root.app.annotationColor : Theme.accent
        border.width: 1
        radius: background.mode === "box" ? 8 * root.zoom : 0
    }
    function createBox(a, b) {
        const id = topology.addAnnotation("box", a.x, a.y, b.x - a.x, b.y - a.y, root.app.annotationColor)
        root.app.tool = "select"
        root.app.setSelection([], [id])
    }
    // Selects devices whose centre, and annotations that lie entirely, inside the rectangle.
    function selectInRect(a, b, additive) {
        let devices = additive ? root.app.selectedDevices.slice() : []
        let notes = additive ? root.app.selectedAnnotations.slice() : []
        for (const d of topology.devices) {
            if (d.x >= a.x && d.x <= b.x && d.y >= a.y && d.y <= b.y && !devices.includes(d.deviceId))
                devices.push(d.deviceId)
        }
        for (let i = 0; i < annotationRepeater.count; ++i) {
            const item = annotationRepeater.itemAt(i)
            if (item && item.x >= a.x && item.y >= a.y && item.x + item.width <= b.x && item.y + item.height <= b.y
                && !notes.includes(item.annotationId))
                notes.push(item.annotationId)
        }
        root.app.setSelection(devices, notes)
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

        // Annotations are created first so they always sit behind cables and devices.
        Repeater {
            id: annotationRepeater
            model: topology.annotations
            AnnotationItem {
                required property var modelData
                annotation: modelData
                app: root.app
                world: worldLayer
            }
        }

        // Snap guides while dragging, resizing or drawing a box, 1 screen pixel wide. They sit above the
        // annotations (so they show over a box's fill) and behind cables and devices.
        // "align": a line; "spacing": a segment across an equal gap, with end ticks 6 screen px long.
        Repeater {
            model: root.app.snapGuides
            Item {
                id: guide
                required property var modelData
                readonly property bool horizontal: modelData.y1 === modelData.y2
                readonly property real thickness: 1 / root.zoom
                readonly property real tick: modelData.kind === "spacing" ? 6 / root.zoom : 0
                x: Math.min(modelData.x1, modelData.x2)
                y: Math.min(modelData.y1, modelData.y2)
                width: Math.abs(modelData.x2 - modelData.x1)
                height: Math.abs(modelData.y2 - modelData.y1)
                Rectangle {
                    color: Theme.accent
                    x: guide.horizontal ? 0 : -guide.thickness / 2
                    y: guide.horizontal ? -guide.thickness / 2 : 0
                    width: guide.horizontal ? guide.width : guide.thickness
                    height: guide.horizontal ? guide.thickness : guide.height
                }
                Repeater {
                    model: guide.tick > 0 ? 2 : 0 // the two end ticks, across the segment
                    Rectangle {
                        required property int index
                        color: Theme.accent
                        x: guide.horizontal ? index * guide.width - guide.thickness / 2 : -guide.tick / 2
                        y: guide.horizontal ? -guide.tick / 2 : index * guide.height - guide.thickness / 2
                        width: guide.horizontal ? guide.thickness : guide.tick
                        height: guide.horizontal ? guide.tick : guide.thickness
                    }
                }
            }
        }

        // Radio range of access points: shown for a selected access point, and for all of
        // them while a wireless computer is selected (so it is clear where to put it).
        Repeater {
            model: topology.devices
            Rectangle {
                required property var modelData
                readonly property bool show: modelData.kind === "accesspoint" && modelData.radioEnabled
                    && (root.app.selectedDevices.includes(modelData.deviceId)
                        || (root.app.selectedDevice !== null && root.app.selectedDevice.kind === "pc" && root.app.selectedDevice.wireless))
                visible: show
                x: modelData.x - width / 2
                y: modelData.y - height / 2
                width: modelData.range * 2
                height: width
                radius: width / 2
                color: Qt.alpha(Theme.accent, 0.05)
                border.color: Qt.alpha(Theme.accent, 0.45)
                border.width: 1
            }
        }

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
            id: cableBand
            readonly property var from: root.app.cableFromId >= 0 ? topology.device(root.app.cableFromId) : null
            visible: from !== null
            x: from ? from.x : 0
            y: (from ? from.y : 0) - 1
            width: from ? Math.hypot(root.cableEnd.x - from.x, root.cableEnd.y - from.y) : 0
            height: 2
            color: Theme.accent
            opacity: 0.7
            transformOrigin: Item.Left
            rotation: from ? Math.atan2(root.cableEnd.y - from.y, root.cableEnd.x - from.x) * 180 / Math.PI : 0
            antialiasing: true
        }
        // Where a quick-added device will go
        Rectangle {
            visible: cableBand.visible && root.pinnedCableEnd !== null
            x: root.cableEnd.x - width / 2
            y: root.cableEnd.y - height / 2
            width: 14; height: 14; radius: 7
            color: Qt.alpha(Theme.accent, 0.25)
            border.color: Theme.accent
            border.width: 1.5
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
        anchors.horizontalCenterOffset: root.leftInset / 2
        visible: topology.devices.length === 0 && topology.annotations.length === 0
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
            text: "Pick a device on the left, then click here to place it.\nUse Connections (C) to connect two devices. Click a device to configure it."
            color: Theme.textMuted
            font.pixelSize: Theme.fontSize
            lineHeight: 1.3
        }
    }

    // Tool hint: centred in the uncovered part, clear of the zoom controls where possible.
    Rectangle {
        x: Math.max(root.leftInset + 8, Math.min((root.leftInset + root.width - width) / 2, zoomRow.x - width - 8))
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
                  ? (root.app.cableFromId >= 0 ? "Click the device to connect to, or empty canvas to add one — Esc to cancel"
                                                 : "Click the first device, or drag a cable out of it")
                  : root.app.tool === "place" ? "Each click on the canvas places one — Esc stops"
                  : root.app.tool === "box" ? "Drag to draw a box — it stays behind your devices"
                  : root.app.tool === "text" ? "Click where the text should go"
                  : root.app.tool === "pan" ? "Drag to move the view"
                  : root.app.selectionCount > 1 ? root.app.selectionCount + " items selected — drag one to move them all, Del to delete" : ""
        }
    }

    // Selected cable: port pickers
    Rectangle {
        id: cableBar
        visible: root.selectedLink !== null
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.horizontalCenterOffset: root.leftInset / 2
        y: 12
        width: cableRow.implicitWidth + 24
        height: 44
        radius: Theme.radius + 2
        color: Theme.surface
        border.color: Theme.border
        border.width: 1

        readonly property bool placeholder: root.selectedLink !== null && root.selectedLink.placeholder === true
        component PortPicker: ComboBox {
            id: picker
            property int deviceId: -1
            property string current: ""
            enabled: !cableBar.placeholder // a cable NetSim does not simulate can only be removed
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
                text: root.selectedLink && topology.device(root.selectedLink.a) ? topology.device(root.selectedLink.a).name : ""
                color: Theme.text; font.pixelSize: 12; font.weight: Font.Medium
            }
            PortPicker { deviceId: root.selectedLink ? root.selectedLink.a : -1; current: root.selectedLink ? root.selectedLink.aName : "" }
            Text { anchors.verticalCenter: parent.verticalCenter; text: "⟷"; color: Theme.textMuted; font.pixelSize: 16 }
            PortPicker { deviceId: root.selectedLink ? root.selectedLink.b : -1; current: root.selectedLink ? root.selectedLink.bName : "" }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.selectedLink && topology.device(root.selectedLink.b) ? topology.device(root.selectedLink.b).name : ""
                color: Theme.text; font.pixelSize: 12; font.weight: Font.Medium
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: cableBar.placeholder
                text: root.selectedLink ? "Not simulated yet" + (root.selectedLink.ptMedium ? ": " + root.selectedLink.ptMedium : "") : ""
                color: Theme.textMuted; font.pixelSize: 12
            }
            ComboBox {
                id: cablePicker
                visible: !cableBar.placeholder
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
    // Selected annotations: colour, text size, delete
    Rectangle {
        visible: root.app.selectedAnnotations.length > 0 && root.selectedLink === null
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.horizontalCenterOffset: root.leftInset / 2
        y: 12
        z: 21
        width: noteRow.implicitWidth + 24
        height: 44
        radius: Theme.radius + 2
        color: Theme.surface
        border.color: Theme.border
        border.width: 1
        readonly property var single: root.app.selectedAnnotations.length === 1
                                      ? topology.annotation(root.app.selectedAnnotations[0]) : null
        Row {
            id: noteRow
            anchors.centerIn: parent
            spacing: 8
            Repeater {
                model: root.app.annotationColors
                Rectangle {
                    required property string modelData
                    anchors.verticalCenter: parent.verticalCenter
                    width: 22; height: 22; radius: 11
                    color: modelData
                    border.width: parent.parent.single && parent.parent.single.color === modelData ? 3 : 0
                    border.color: Theme.text
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.app.setSelectionColor(modelData) }
                }
            }
            Rectangle { width: 1; height: 22; color: Theme.border; anchors.verticalCenter: parent.verticalCenter }
            Btn {
                anchors.verticalCenter: parent.verticalCenter
                visible: parent.parent.single !== null && parent.parent.single.kind === "text"
                text: "A−"; tip: "Smaller text"
                onClicked: parent.parent.single.fontSize = parent.parent.single.fontSize - 2
            }
            Btn {
                anchors.verticalCenter: parent.verticalCenter
                visible: parent.parent.single !== null && parent.parent.single.kind === "text"
                text: "A+"; tip: "Larger text"
                onClicked: parent.parent.single.fontSize = parent.parent.single.fontSize + 2
            }
            Btn {
                anchors.verticalCenter: parent.verticalCenter
                visible: parent.parent.single !== null && parent.parent.single.kind === "text"
                text: "Edit"; tip: "Edit the text (or double-click it)"
                onClicked: root.app.editAnnotation(parent.parent.single.annotationId)
            }
            Btn { anchors.verticalCenter: parent.verticalCenter; text: "Delete"; onClicked: root.app.deleteSelection() }
        }
    }

    // Remembered so the cable stays selected after its id changes when a port is moved.
    property int selectedLinkA: selectedLink ? selectedLink.a : selectedLinkA
    property int selectedLinkB: selectedLink ? selectedLink.b : selectedLinkB

    // Zoom controls
    Row {
        id: zoomRow
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 12
        spacing: 4
        Btn { text: "−"; width: 30; onClicked: root.zoomAt(root.width / 2, root.height / 2, 1 / 1.2) }
        Btn { text: Math.round(root.zoom * 100) + "%"; width: 56; tip: "Reset zoom"; onClicked: root.zoomAt(root.width / 2, root.height / 2, 1 / root.zoom) }
        Btn { text: "Fit"; width: 40; tip: "Show the whole network"; onClicked: root.fitToContent() }
        Btn { text: "+"; width: 30; onClicked: root.zoomAt(root.width / 2, root.height / 2, 1.2) }
    }
}
