import QtQuick
import QtQuick.Controls.Basic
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
    title: (topology.fileName !== "" ? topology.fileName : "Untitled") + (topology.dirty ? " •" : "") + " — NetSim"

    // "select" | "cable" | "place"
    property string tool: "select"
    // Catalog id of the device the place tool puts down, e.g. "2911".
    property string placeModel: "PC-PT"
    // "auto" | "straight" | "cross" | "fiber" | "serial"
    property string cableType: "auto"
    function startPlacing(model) { placeModel = model; tool = "place" }
    property int selectedDeviceId: -1
    property int selectedLinkId: -1
    property int cableFromId: -1
    readonly property var selectedDevice: {
        topology.devices // re-evaluate when devices come and go
        return selectedDeviceId >= 0 ? topology.device(selectedDeviceId) : null
    }
    onToolChanged: cableFromId = -1
    // A hidden inspector must not keep the keyboard: Delete would edit an invisible field.
    onSelectedDeviceIdChanged: if (selectedDeviceId < 0) canvas.forceActiveFocus()
    onSelectedDeviceChanged: if (selectedDevice === null && selectedDeviceId >= 0) selectedDeviceId = -1

    function toast(message) { toastText.text = message; toastTimer.restart() }
    function pulseDevice(id) { canvas.pulseDevice(id) }
    function selectDevice(id) { selectedLinkId = -1; selectedDeviceId = id; pulseDevice(id) }

    function canvasClicked(worldPos) {
        if (tool === "place") {
            const id = topology.addDevice(placeModel, worldPos.x, worldPos.y)
            tool = "select"
            selectedLinkId = -1
            selectedDeviceId = id
        } else if (tool === "cable") {
            cableFromId = -1
        } else {
            selectedDeviceId = -1
            selectedLinkId = -1
        }
    }
    function deviceClicked(id) {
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
        selectedLinkId = -1
        selectedDeviceId = id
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
        if (selectedDeviceId >= 0) {
            const id = selectedDeviceId
            selectedDeviceId = -1
            topology.removeDevice(id)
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
    function resetSelection() { selectedDeviceId = -1; selectedLinkId = -1; cableFromId = -1; tool = "select" }
    function newFile() { guarded(() => { resetSelection(); topology.newFile() }) }
    function openFile() { guarded(() => openDialog.open()) }
    function saveFile(then) {
        saveDialog.then = then || null
        if (currentFile.toString() !== "")
            doSave(currentFile)
        else
            saveDialog.open()
    }
    property url currentFile: ""
    function doSave(url) {
        let target = url
        if (!target.toString().toLowerCase().endsWith(".json"))
            target = Qt.url(target.toString() + ".netsim.json")
        const error = topology.save(target)
        if (error !== "") {
            errorDialog.text = error
            errorDialog.open()
            return
        }
        currentFile = target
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
        currentFile = url
    }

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
        nameFilters: ["Network files (*.netsim.json *.json)", "All files (*)"]
        onAccepted: app.doOpen(selectedFile)
    }
    FileDialog {
        id: saveDialog
        property var then: null
        title: "Save network"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Network files (*.netsim.json)"]
        onAccepted: app.doSave(selectedFile)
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
    Shortcut { sequences: [StandardKey.New]; onActivated: app.newFile() }
    Shortcut { sequences: [StandardKey.Open]; onActivated: app.openFile() }
    Shortcut { sequences: [StandardKey.Save]; onActivated: app.saveFile() }
    Shortcut { sequences: ["Delete", "Backspace"]; onActivated: app.deleteSelection() }
    Shortcut { sequence: "C"; onActivated: app.tool = "cable" }
    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (app.tool !== "select" || app.cableFromId >= 0)
                app.tool = "select"
            else { app.selectedDeviceId = -1; app.selectedLinkId = -1 }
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
                    if (!canvas.containsScene(scenePos))
                        return
                    const w = canvas.sceneToWorld(scenePos)
                    app.startPlacing(kind)
                    app.canvasClicked(w)
                }
                onDragCancelled: ghost.visible = false
            }

            Workspace {
                id: canvas
                Layout.fillWidth: true
                Layout.fillHeight: true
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
