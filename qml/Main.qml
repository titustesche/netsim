import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: app
    width: 1360
    height: 860
    minimumWidth: 900
    minimumHeight: 560
    visible: true
    color: Theme.bg
    // Just the document: Qt appends the application name where the platform expects it
    // (not on macOS, where a window title is the document name).
    title: (topology.fileName !== "" ? topology.fileName : "Untitled") + (topology.dirty ? " •" : "")

    // On macOS this becomes the system menu bar at the top of the screen; elsewhere it is
    // a menu bar inside the window. Single-key tool shortcuts are deliberately not menu
    // shortcuts: a native menu would swallow those keys while typing in a field.
    menuBar: MenuBar {
        Menu {
            title: qsTr("&File")
            Action { text: qsTr("&New"); shortcut: StandardKey.New; onTriggered: app.newFile() }
            Action { text: qsTr("&Open…"); shortcut: StandardKey.Open; onTriggered: app.openFile() }
            MenuSeparator { }
            Action { text: qsTr("&Save"); shortcut: StandardKey.Save; onTriggered: app.saveFile() }
            Action { text: qsTr("Save &As…"); shortcut: StandardKey.SaveAs; onTriggered: app.saveFileAs() }
            MenuSeparator { }
            // Qt moves these two into the application menu on macOS.
            Action { text: qsTr("About NetSim"); onTriggered: aboutDialog.open() }
            Action { text: qsTr("Quit NetSim"); shortcut: StandardKey.Quit; onTriggered: app.close() }
        }
        Menu {
            title: qsTr("&Edit")
            Action { text: qsTr("Select &All"); shortcut: StandardKey.SelectAll; onTriggered: app.selectAll() }
            Action {
                text: qsTr("&Delete Selection")
                enabled: app.selectionCount > 0 || app.selectedLinkId >= 0
                onTriggered: app.deleteSelection()
            }
        }
        Menu {
            title: qsTr("&View")
            Action { text: qsTr("Zoom &In"); shortcut: StandardKey.ZoomIn; onTriggered: canvas.zoomAt(canvas.width / 2, canvas.height / 2, 1.2) }
            Action { text: qsTr("Zoom &Out"); shortcut: StandardKey.ZoomOut; onTriggered: canvas.zoomAt(canvas.width / 2, canvas.height / 2, 1 / 1.2) }
            Action { text: qsTr("&Actual Size"); shortcut: "Ctrl+0"; onTriggered: canvas.zoomAt(canvas.width / 2, canvas.height / 2, 1 / canvas.zoom) }
            Action { text: qsTr("Zoom to &Fit"); shortcut: "Ctrl+9"; onTriggered: canvas.fitToContent() }
            MenuSeparator { }
            Action { text: qsTr("&Device Shortcuts…"); onTriggered: app.openShortcutsDialog() }
            MenuSeparator { }
            Action {
                text: qsTr("&Realtime Mode"); checkable: true
                checked: simulation.mode === "realtime"
                onTriggered: simulation.mode = "realtime"
            }
            Action {
                text: qsTr("&Simulation Mode"); checkable: true
                checked: simulation.mode === "simulation"
                onTriggered: simulation.mode = "simulation"
            }
        }
        Menu {
            title: qsTr("&Tools")
            Action { text: qsTr("Select") + "\t(V)"; checkable: true; checked: app.tool === "select"; onTriggered: app.tool = "select" }
            Action { text: qsTr("Pan") + "\t(H)"; checkable: true; checked: app.tool === "pan"; onTriggered: app.tool = "pan" }
            Action { text: qsTr("Cable") + "\t(C)"; checkable: true; checked: app.tool === "cable"; onTriggered: app.startCable() }
            MenuSeparator { }
            Action { text: qsTr("Box") + "\t(B)"; checkable: true; checked: app.tool === "box"; onTriggered: app.tool = "box" }
            Action { text: qsTr("Text") + "\t(T)"; checkable: true; checked: app.tool === "text"; onTriggered: app.tool = "text" }
        }
        Menu {
            title: qsTr("&Simulation")
            Action {
                text: simulation.playing ? qsTr("&Pause") : qsTr("&Play")
                enabled: simulation.mode === "simulation"
                onTriggered: simulation.playing ? simulation.pause() : simulation.play()
            }
            Action {
                text: qsTr("&Step"); shortcut: "Ctrl+Right"
                enabled: simulation.mode === "simulation" && !simulation.playing
                onTriggered: simulation.step()
            }
            MenuSeparator { }
            Action { text: qsTr("&Clear Events"); onTriggered: simulation.reset() }
        }
    }

    // "select" | "pan" | "cable" | "place" | "box" | "text"
    property string tool: "select"
    // Catalog id of the device the place tool puts down, e.g. "2911".
    property string placeModel: "PC-PT"
    // "auto" | "straight" | "cross" | "fiber" | "serial"
    property string cableType: "auto"
    // Arms the place tool: every canvas click places one `model` until Esc or another tool.
    function startPlacing(model) { placeModel = model; tool = "place" }
    // The automatic cable (the `C` key); other cable types are chosen under Connections.
    function startCable() { cableType = "auto"; tool = "cable" }
    // Opens the key capture for one model / the list of all device shortcuts.
    function editShortcut(model, name) { shortcutCapture.start(model, name) }
    function openShortcutsDialog() { shortcutsDialog.open() }
    // True while the keyboard goes to text (a field, the terminal, an editable combo box or
    // spin box): device shortcuts are then ignored. Read-only text (the terminal's output,
    // focused by selecting in it) takes no typing, so it does not count.
    function typing() {
        const focused = activeFocusItem
        return !!focused && (focused instanceof TextInput || focused instanceof TextEdit) && !focused.readOnly
    }
    // Puts one device down and selects it; the tool stays as it is.
    function placeDevice(model, worldPos) {
        const id = topology.addDevice(model, worldPos.x, worldPos.y)
        if (id >= 0) {
            selectedLinkId = -1
            selectedDeviceId = id
        }
        return id
    }
    // Selection. `selectedDeviceId` is the single device shown in the inspector (-1 when
    // none or several are selected); the arrays hold the full selection.
    property int selectedDeviceId: -1
    property int selectedLinkId: -1
    property var selectedDevices: []
    property var selectedAnnotations: []
    readonly property int selectionCount: selectedDevices.length + selectedAnnotations.length
    property int editingAnnotationId: -1
    property string annotationColor: "#3b82f6"
    readonly property var annotationColors: ["#3b82f6", "#22c55e", "#f59e0b", "#ef4444", "#a855f7", "#64748b"]
    property bool syncingSelection: false

    function setSelection(devices, annotations) {
        syncingSelection = true
        selectedLinkId = -1
        selectedDevices = devices
        selectedAnnotations = annotations
        selectedDeviceId = devices.length === 1 && annotations.length === 0 ? devices[0] : -1
        syncingSelection = false
        if (selectedDeviceId < 0)
            canvas.forceActiveFocus()
    }
    function clearSelection() { setSelection([], []) }
    function toggled(list, id) { return list.includes(id) ? list.filter(v => v !== id) : list.concat([id]) }
    // ---- Dragging with alignment snapping ----
    // A drag positions everything absolutely: start geometry + the total offset since the press,
    // so snapped offsets never accumulate. The workspace draws the guide lines.
    property var snapGuides: [] // [{x1, y1, x2, y2, kind: "align" | "spacing"}] in world coordinates
    property var dragState: null
    readonly property real snapThreshold: 8 / canvas.zoom // 8 screen pixels in world units
    // Every device and annotation except the given ids, as targets for `snapper`.
    function snapTargets(deviceIds, annotationIds) { return canvas.snapTargets(deviceIds, annotationIds) }
    // What to move when one item is grabbed: the whole selection if the item is part of one.
    function dragSet(deviceId, annotationId) {
        const inSelection = deviceId >= 0 ? selectedDevices.includes(deviceId) : selectedAnnotations.includes(annotationId)
        if (inSelection && selectionCount > 1)
            return { devices: selectedDevices.slice(), annotations: selectedAnnotations.slice() }
        return { devices: deviceId >= 0 ? [deviceId] : [], annotations: annotationId >= 0 ? [annotationId] : [] }
    }
    function beginDrag(deviceIds, annotationIds) {
        const devices = [], notes = []
        let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity
        let box = false
        const include = r => {
            minX = Math.min(minX, r.x); minY = Math.min(minY, r.y)
            maxX = Math.max(maxX, r.x + r.width); maxY = Math.max(maxY, r.y + r.height)
        }
        for (const id of deviceIds) {
            const d = topology.device(id)
            if (!d)
                continue
            devices.push({ id: id, x: d.x, y: d.y })
            include(canvas.deviceRect(d))
        }
        for (const id of annotationIds) {
            const a = topology.annotation(id)
            if (!a)
                continue
            notes.push({ id: id, x: a.x, y: a.y, width: a.width, height: a.height })
            const r = canvas.annotationRect(id)
            if (r)
                include(r)
            if (a.kind === "box")
                box = true
        }
        dragState = {
            devices: devices, annotations: notes, box: box,
            rect: minX === Infinity ? null : Qt.rect(minX, minY, maxX - minX, maxY - minY),
            targets: canvas.snapTargets(deviceIds, annotationIds)
        }
    }
    // dx/dy: the total offset in world coordinates since the press.
    function dragTo(dx, dy) {
        if (!dragState)
            return
        if (uiSettings.snapEnabled && dragState.rect) {
            const r = snapper.move(dragState.rect, dragState.box, Qt.point(dx, dy), dragState.targets, snapThreshold)
            dx = r.dx
            dy = r.dy
            snapGuides = r.guides
        } else if (snapGuides.length > 0) {
            snapGuides = []
        }
        for (const s of dragState.devices) {
            const d = topology.device(s.id)
            if (d)
                d.setPosition(s.x + dx, s.y + dy)
        }
        for (const s of dragState.annotations) {
            const a = topology.annotation(s.id)
            if (a)
                a.setGeometry(s.x + dx, s.y + dy, s.width, s.height)
        }
    }
    function endDrag() {
        dragState = null
        snapGuides = []
    }
    // A box edge being dragged (resize handle or the box tool): returns the rectangle to use,
    // snapped when snapping is on, and shows its guides. Cleared again with endDrag().
    function snapResize(rect, left, right, top, bottom, targets) {
        if (!uiSettings.snapEnabled) {
            if (snapGuides.length > 0)
                snapGuides = []
            return rect
        }
        const r = snapper.resize(rect, left, right, top, bottom, targets, snapThreshold)
        snapGuides = r.guides
        return Qt.rect(r.x, r.y, r.width, r.height)
    }
    function selectAll() {
        // With a menu shortcut, Cmd+A arrives here even while typing: then it means the text.
        const focused = app.activeFocusItem
        if (focused && typeof focused.selectAll === "function" && typeof focused.cursorPosition === "number") {
            focused.selectAll()
            return
        }
        tool = "select"
        setSelection(topology.devices.map(d => d.deviceId), topology.annotations.map(a => a.annotationId))
    }
    // Double-click is detected here rather than with the platform's double-click event:
    // two clicks on the same text note within 400 ms start editing it.
    property int lastClickedAnnotation: -1
    property double lastAnnotationClick: 0
    function annotationClicked(id, shift) {
        if (tool !== "select" || editingAnnotationId === id)
            return
        const now = Date.now()
        const again = !shift && id === lastClickedAnnotation && now - lastAnnotationClick < 400
        lastClickedAnnotation = id
        lastAnnotationClick = now
        const a = topology.annotation(id)
        if (again && a && a.kind === "text") {
            editAnnotation(id)
        } else if (shift) {
            setSelection(selectedDevices, toggled(selectedAnnotations, id))
        } else {
            setSelection([], [id])
        }
    }
    function editAnnotation(id) { setSelection([], [id]); editingAnnotationId = id }
    function finishEditing(id, text) {
        if (editingAnnotationId !== id)
            return
        editingAnnotationId = -1
        const a = topology.annotation(id)
        if (!a)
            return
        if (text.trim() === "") {
            setSelection(selectedDevices, selectedAnnotations.filter(v => v !== id))
            topology.removeAnnotation(id) // an empty note is no note
        } else {
            a.text = text
        }
    }
    function setSelectionColor(color) {
        annotationColor = color
        for (const id of selectedAnnotations) {
            const a = topology.annotation(id)
            if (a)
                a.color = color
        }
    }
    property int cableFromId: -1
    readonly property var selectedDevice: {
        topology.devices // re-evaluate when devices come and go
        return selectedDeviceId >= 0 ? topology.device(selectedDeviceId) : null
    }
    onToolChanged: { cableFromId = -1; quickAdd.closeQuietly() }
    // A hidden inspector must not keep the keyboard: Delete would edit an invisible field.
    onSelectedDeviceIdChanged: {
        if (!syncingSelection) {
            // Set directly (inspector, diagnostics, placing a device): becomes the whole selection.
            selectedDevices = selectedDeviceId >= 0 ? [selectedDeviceId] : []
            selectedAnnotations = []
        }
        if (selectedDeviceId < 0)
            canvas.forceActiveFocus()
    }
    onSelectedLinkIdChanged: {
        if (selectedLinkId >= 0 && !syncingSelection) {
            selectedDevices = []
            selectedAnnotations = []
        }
    }
    onSelectedDeviceChanged: if (selectedDevice === null && selectedDeviceId >= 0) selectedDeviceId = -1

    function toast(message) { toastText.text = message; toastTimer.restart() }
    function pulseDevice(id) { canvas.pulseDevice(id) }
    function selectDevice(id) { selectedLinkId = -1; selectedDeviceId = id; pulseDevice(id) }

    // The press that dismissed the quick-add popup is not a click on the canvas.
    property bool clickSwallowed: false
    function swallowCanvasClick() { clickSwallowed = true; swallowTimer.restart() }
    Timer { id: swallowTimer; interval: 1000; onTriggered: app.clickSwallowed = false }
    function canvasClicked(worldPos) {
        if (clickSwallowed) {
            clickSwallowed = false
            return
        }
        if (tool === "place") {
            placeDevice(placeModel, worldPos) // sticky: the place tool stays armed
        } else if (tool === "cable") {
            if (cableFromId >= 0)
                openQuickAdd(worldPos, false)
        } else if (tool === "text") {
            const id = topology.addAnnotation("text", worldPos.x, worldPos.y, 0, 0, annotationColor)
            tool = "select"
            editAnnotation(id)
        } else {
            clearSelection()
        }
    }
    function deviceClicked(id, shift) {
        clickSwallowed = false
        if (tool === "cable") {
            if (cableFromId < 0) {
                cableFromId = id
            } else if (cableFromId !== id) {
                const from = cableFromId
                const error = topology.connectDevices(from, id, cableType)
                cableFromId = -1
                if (error !== "")
                    toast(error)
                else
                    selectLinkBetween(from, id)
            }
            return
        }
        if (tool !== "select") {
            tool = "select"
        }
        if (shift)
            setSelection(toggled(selectedDevices, id), selectedAnnotations)
        else
            setSelection([id], [])
    }
    // Cable tool: a cable pulled out of a device (see DeviceItem). It replaces any first device.
    function startCableDrag(id) { quickAdd.closeQuietly(); clickSwallowed = false; cableFromId = id }
    function cableDragMoved(worldPos) { canvas.hover = worldPos }
    // Released on another device: connects; on empty canvas: quick-add; elsewhere: cancelled.
    function cableDragReleased(scenePos) {
        if (!canvas.containsScene(scenePos) || palette.flyoutContainsScene(scenePos)) {
            cableFromId = -1
            return
        }
        const worldPos = canvas.sceneToWorld(scenePos)
        const target = canvas.deviceAt(worldPos)
        clickSwallowed = false
        if (target === cableFromId)
            return // back on the first device: it stays chosen
        if (target >= 0)
            deviceClicked(target, false)
        else
            openQuickAdd(worldPos, true)
    }
    // Lists the devices that can be placed at `worldPos` and cabled to the first device.
    function openQuickAdd(worldPos, dragged) {
        quickAdd.clearOnCancel = dragged
        quickAdd.openAt(worldPos, cableFromId, cableType)
    }
    function linkClicked(id) {
        if (tool !== "select")
            return
        selectedDeviceId = -1
        selectedLinkId = id
    }
    // Selects the newest cable between two devices (cable ids change when a port is moved).
    function selectLinkBetween(a, b) {
        const links = topology.links
        for (let i = links.length - 1; i >= 0; --i) {
            const l = links[i]
            if ((l.a === a && l.b === b) || (l.a === b && l.b === a)) {
                selectedDeviceId = -1
                selectedLinkId = l.linkId
                return
            }
        }
    }
    function deleteSelection() {
        if (selectionCount > 0) {
            const devices = selectedDevices, annotations = selectedAnnotations
            clearSelection()
            for (const id of devices)
                topology.removeDevice(id)
            for (const id of annotations)
                topology.removeAnnotation(id)
        } else if (selectedLinkId >= 0) {
            const id = selectedLinkId
            selectedLinkId = -1
            topology.removeLink(id)
        }
    }
    function showDiagnostics(anchor) {
        const p = anchor.mapToItem(app.contentItem, 0, anchor.height + 6)
        diagnostics.x = Math.min(p.x, app.width - diagnostics.width - 10)
        diagnostics.y = p.y
        diagnostics.open()
    }

    // ---- files ----
    property var afterGuard: null
    function guarded(action) {
        if (topology.dirty && topology.devices.length > 0) {
            afterGuard = action
            unsavedDialog.open()
        } else {
            action()
        }
    }
    function resetSelection() { editingAnnotationId = -1; clearSelection(); cableFromId = -1; tool = "select" }
    function newFile() { guarded(() => { resetSelection(); topology.newFile(); suggestedFile = "" }) }
    function openFile() { guarded(() => openDialog.open()) }
    function saveFile(then) {
        saveDialog.then = then || null
        if (currentFile.toString() !== "" && !topology.needsNewName)
            doSave(currentFile)
        else
            openSaveDialog()
    }
    function saveFileAs() { saveDialog.then = null; openSaveDialog() }
    function openSaveDialog() {
        if (suggestedFile.toString() !== "")
            saveDialog.selectedFile = suggestedFile
        saveDialog.open()
    }
    property url currentFile: ""
    // The name Save proposes for an opened activity: lab.pka is saved as lab.pkt next to it.
    property url suggestedFile: ""
    function doSave(url) {
        let target = url
        if (!target.toString().toLowerCase().endsWith(".pkt"))
            target = Qt.url(target.toString() + ".pkt")
        const error = topology.save(target)
        if (error !== "") {
            errorDialog.text = error
            errorDialog.open()
            return
        }
        currentFile = target
        suggestedFile = ""
        if (topology.saveWarnings.length > 0)
            saveWarningsDialog.open()
        if (saveDialog.then) {
            const then = saveDialog.then
            saveDialog.then = null
            then()
        }
    }
    function doOpen(url) {
        resetSelection()
        const error = topology.load(url)
        if (error !== "") {
            errorDialog.text = "Could not open the file.\n" + error
            errorDialog.open()
            return
        }
        // A Packet Tracer 9 file is saved back; an older one or an activity needs a new name.
        currentFile = topology.needsNewName ? "" : url
        const name = url.toString()
        suggestedFile = topology.needsNewName && name.toLowerCase().endsWith(".pka")
                ? Qt.url(name.slice(0, -4) + ".pkt") : ""
        Qt.callLater(canvas.fitToContent)
        if (topology.imported || topology.importWarnings.length > 0)
            importDialog.open()
    }

    // A file given on the command line is already loaded when the window appears.
    Component.onCompleted: Qt.callLater(canvas.fitToContent)

    property bool closeConfirmed: false
    onClosing: close => {
        if (!closeConfirmed && topology.dirty && topology.devices.length > 0) {
            close.accepted = false
            guarded(() => { closeConfirmed = true; app.close() })
        }
    }

    FileDialog {
        id: openDialog
        title: "Open network"
        fileMode: FileDialog.OpenFile
        nameFilters: ["Packet Tracer files (*.pkt *.pka)", "All files (*)"]
        onAccepted: app.doOpen(selectedFile)
    }
    FileDialog {
        id: saveDialog
        property var then: null
        title: "Save network"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Packet Tracer (*.pkt)"]
        onAccepted: app.doSave(selectedFile)
    }
    // Result of importing a Packet Tracer file
    Dialog {
        id: importDialog
        anchors.centerIn: parent
        width: Math.min(620, app.width - 80)
        modal: true
        title: "Packet Tracer file imported"
        standardButtons: Dialog.Ok
        background: Rectangle { radius: Theme.radius + 2; color: Theme.surface; border.color: Theme.border; border.width: 1 }
        contentItem: Column {
            spacing: 10
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: Theme.text
                font.pixelSize: Theme.fontSize
                text: topology.devices.length + " devices and " + topology.links.length + " cables were opened. "
                      + (!topology.needsNewName ? "Save writes your changes back to the Packet Tracer file."
                                                : "Save stores this network as a new file.")
            }
            // Why Save writes a new file (an older Packet Tracer version or an activity).
            Text {
                visible: topology.importNotice !== ""
                width: parent.width
                wrapMode: Text.WordWrap
                color: Theme.text
                font.pixelSize: Theme.fontSize
                text: topology.importNotice
            }
            Text {
                visible: topology.importWarnings.length > 0
                width: parent.width
                wrapMode: Text.WordWrap
                color: Theme.warn
                font.pixelSize: Theme.fontSize
                font.weight: Font.Medium
                text: "Not everything could be carried over:"
            }
            Flickable {
                visible: topology.importWarnings.length > 0
                width: parent.width
                height: Math.min(warningColumn.implicitHeight, 280)
                contentHeight: warningColumn.implicitHeight
                clip: true
                Column {
                    id: warningColumn
                    width: parent.width
                    spacing: 4
                    Repeater {
                        model: topology.importWarnings
                        Text {
                            required property string modelData
                            width: warningColumn.width
                            wrapMode: Text.WordWrap
                            color: Theme.text
                            font.pixelSize: 12
                            text: "•  " + modelData
                        }
                    }
                }
            }
        }
    }
    MessageDialog {
        id: saveWarningsDialog
        title: "Saved"
        text: "Not everything was kept in the saved file."
        informativeText: topology.saveWarnings.join("\n")
        buttons: MessageDialog.Ok
    }
    MessageDialog {
        id: aboutDialog
        title: "About NetSim"
        text: "NetSim " + Qt.application.version
        informativeText: "A network simulator for learning: build a topology, configure it, and watch the packets.\n\nOpens and saves Cisco Packet Tracer files (.pkt)."
        buttons: MessageDialog.Ok
    }
    MessageDialog {
        id: errorDialog
        title: "NetSim"
        buttons: MessageDialog.Ok
    }
    MessageDialog {
        id: unsavedDialog
        title: "Unsaved changes"
        text: "Save the changes to this network first?"
        buttons: MessageDialog.Save | MessageDialog.Discard | MessageDialog.Cancel
        onButtonClicked: (button, role) => {
            const action = app.afterGuard
            app.afterGuard = null
            if (button === MessageDialog.Save)
                app.saveFile(action)
            else if (button === MessageDialog.Discard && action)
                action()
        }
    }

    // ---- shortcuts ----
    // New, Open, Save, Select All, zoom and Quit are menu actions (see menuBar).
    Shortcut { sequences: ["Delete", "Backspace"]; onActivated: app.deleteSelection() }
    Shortcut { sequence: "C"; onActivated: app.startCable() }
    Shortcut { sequence: "V"; onActivated: app.tool = "select" }
    Shortcut { sequence: "H"; onActivated: app.tool = "pan" }
    Shortcut { sequence: "B"; onActivated: app.tool = "box" }
    Shortcut { sequence: "T"; onActivated: app.tool = "text" }
    // Device shortcuts (uiSettings: key -> model id) start placing that model.
    Instantiator {
        model: Object.keys(uiSettings.shortcuts)
        delegate: Shortcut {
            required property string modelData
            sequence: modelData
            onActivated: {
                const model = uiSettings.shortcuts[modelData]
                if (model && !app.typing())
                    app.startPlacing(model)
            }
        }
    }
    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (app.tool !== "select" || app.cableFromId >= 0 || palette.openCategory !== "") {
                app.tool = "select"
                palette.closeFlyout()
            } else {
                app.clearSelection()
            }
        }
    }

    // ---- layout ----
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Toolbar { Layout.fillWidth: true; app: app }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            DevicePalette {
                id: palette
                Layout.fillHeight: true
                z: 2 // its flyout overlays the canvas
                app: app
                onDragMoved: (kind, scenePos) => {
                    ghost.kind = palette.iconOf(kind)
                    const p = app.contentItem.mapFromItem(null, scenePos.x, scenePos.y)
                    ghost.x = p.x - ghost.width / 2
                    ghost.y = p.y - ghost.height / 2
                    ghost.visible = true
                }
                onDragDropped: (kind, scenePos) => {
                    ghost.visible = false
                    if (!canvas.containsScene(scenePos) || palette.flyoutContainsScene(scenePos))
                        return
                    // Places exactly one device and leaves the tool as it was.
                    if (app.placeDevice(kind, canvas.sceneToWorld(scenePos)) >= 0)
                        palette.noteUsed(kind)
                }
                onDragCancelled: ghost.visible = false
            }

            Workspace {
                id: canvas
                Layout.fillWidth: true
                Layout.fillHeight: true
                leftInset: palette.flyoutWidth
                pinnedCableEnd: quickAdd.visible ? quickAdd.worldPos : null
                app: app
            }

            Inspector {
                id: inspector
                Layout.fillHeight: true
                visible: app.selectedDevice !== null
                app: app
                device: app.selectedDevice
            }
        }

        SimulationDock {
            Layout.fillWidth: true
            visible: simulation.mode === "simulation"
            app: app
        }
    }

    DeviceIcon { id: ghost; visible: false; width: 52; height: 52; opacity: 0.7; z: 100 }

    DiagnosticsPopup { id: diagnostics; app: app }
    QuickAddPopup { id: quickAdd; app: app; workspace: canvas }
    ShortcutsDialog { id: shortcutsDialog; capture: shortcutCapture }
    ShortcutCapture { id: shortcutCapture; z: 10 } // above the shortcuts dialog

    // Toast
    Rectangle {
        id: toastBox
        anchors.horizontalCenter: parent.horizontalCenter
        y: 62
        z: 50
        width: toastText.implicitWidth + 28
        height: 34
        radius: 17
        color: Theme.bad
        visible: opacity > 0
        opacity: toastTimer.running ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 200 } }
        Text { id: toastText; anchors.centerIn: parent; color: "white"; font.pixelSize: Theme.fontSize }
        Timer { id: toastTimer; interval: 4500 }
    }
}
