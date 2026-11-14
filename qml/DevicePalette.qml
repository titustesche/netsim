import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Tools and the device catalog. Click a device then click the canvas, or drag it there.
// Entries with a ▾ offer several models of the same family.
Rectangle {
    id: root
    required property var app
    width: 84
    color: Theme.surface

    // Emitted while a device is dragged out of the palette (scene coordinates).
    signal dragMoved(string model, point scenePos)
    signal dragDropped(string model, point scenePos)
    signal dragCancelled()

    // Model currently offered by each multi-model entry.
    property string switchModel: "2960-24TT"
    property string l3SwitchModel: "3560-24PS"
    property string routerModel: "2911"

    function modelInfo(id) {
        const families = topology.catalog
        for (let f = 0; f < families.length; ++f)
            for (let m = 0; m < families[f].models.length; ++m)
                if (families[f].models[m].id === id)
                    return families[f].models[m]
        return null
    }
    function iconOf(id) { const info = modelInfo(id); return info ? info.icon : "pc" }
    function familyModels(name) {
        const families = topology.catalog
        for (let f = 0; f < families.length; ++f)
            if (families[f].family === name)
                return families[f].models
        return []
    }
    // Short label that fits under the icon: "2960-24TT" -> "2960".
    function shortName(id) {
        const info = modelInfo(id)
        if (!info)
            return ""
        return info.name.replace(/-24.*$/, "").replace("ISR ", "")
    }

    readonly property var cableLabels: ({ "auto": "Auto cable", "straight": "Straight", "cross": "Crossover", "fiber": "Fibre", "serial": "Serial" })

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }

    component Entry: Rectangle {
        id: entry
        property bool active: false
        property string label
        property string hint
        property string dragModel: ""    // non-empty: can be dragged onto the canvas
        property bool hasMenu: false
        signal activated()
        signal menuRequested()
        default property alias content: holder.data

        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 9
        implicitHeight: 50
        radius: Theme.radius
        color: active ? Qt.alpha(Theme.accent, 0.18) : area.containsMouse ? Theme.surfaceAlt : "transparent"
        border.width: active ? 1 : 0
        border.color: Theme.accent

        Item { id: holder; width: 28; height: 28; anchors.horizontalCenter: parent.horizontalCenter; y: 4 }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 3
            width: parent.width - 6
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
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
                if (!pressed || entry.dragModel === "")
                    return
                if (!dragging && Math.hypot(mouse.x - start.x, mouse.y - start.y) > 6)
                    dragging = true
                if (dragging)
                    root.dragMoved(entry.dragModel, mapToItem(null, mouse.x, mouse.y))
            }
            onReleased: mouse => {
                if (dragging) {
                    dragging = false
                    root.dragDropped(entry.dragModel, mapToItem(null, mouse.x, mouse.y))
                } else {
                    entry.activated()
                }
            }
            onCanceled: { dragging = false; root.dragCancelled() }
        }
        // Model / type chooser
        Rectangle {
            visible: entry.hasMenu
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 2
            width: 18; height: 18; radius: 4
            color: menuArea.containsMouse ? Theme.border : "transparent"
            Text { anchors.centerIn: parent; text: "▾"; color: Theme.textMuted; font.pixelSize: 12 }
            MouseArea { id: menuArea; anchors.fill: parent; hoverEnabled: true; onClicked: entry.menuRequested() }
            ToolTip.visible: menuArea.containsMouse; ToolTip.delay: 500; ToolTip.text: "Choose a model"
        }
        ToolTip.visible: area.containsMouse && !area.pressed && entry.hint !== ""
        ToolTip.delay: 700
        ToolTip.text: entry.hint
    }

    component DeviceEntry: Entry {
        property string model
        readonly property var info: root.modelInfo(model)
        active: root.app.tool === "place" && root.app.placeModel === model
        dragModel: model
        hint: info ? info.name + " — " + info.description : ""
        onActivated: active ? root.app.tool = "select" : root.app.startPlacing(model)
        DeviceIcon { anchors.fill: parent; kind: parent.parent.info ? parent.parent.info.icon : "pc" }
    }

    // Popup list shared by the model and cable choosers.
    Popup {
        id: chooser
        property var items: []          // [{id, name, description}]
        property string current: ""
        property var choose: null       // function(id)
        x: root.width + 4
        width: 280
        padding: 6
        background: Rectangle { radius: Theme.radius + 2; color: Theme.surface; border.color: Theme.border; border.width: 1 }
        contentItem: Column {
            spacing: 2
            Repeater {
                model: chooser.items
                Rectangle {
                    required property var modelData
                    width: 268
                    height: 40
                    radius: Theme.radius
                    color: modelData.id === chooser.current ? Qt.alpha(Theme.accent, 0.18) : itemArea.containsMouse ? Theme.surfaceAlt : "transparent"
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        x: 10
                        Text { text: modelData.name; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                        Text { text: modelData.description; color: Theme.textMuted; font.pixelSize: Theme.smallFont; visible: text !== "" }
                    }
                    MouseArea {
                        id: itemArea
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: { chooser.choose(modelData.id); chooser.close() }
                    }
                }
            }
        }
    }
    function openChooser(entry, items, current, choose) {
        chooser.items = items
        chooser.current = current
        chooser.choose = choose
        chooser.y = Math.max(4, Math.min(entry.mapToItem(root, 0, 0).y, root.height - items.length * 42 - 20))
        chooser.open()
    }

    Flickable {
        anchors.fill: parent
        anchors.topMargin: 8
        contentHeight: column.implicitHeight + 12
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: column
            width: root.width
            spacing: 2

            Entry {
                label: "Select"; hint: "Click to select, drag on empty space to select several, Shift adds (V)"
                active: root.app.tool === "select"
                onActivated: root.app.tool = "select"
                Text { anchors.centerIn: parent; text: "↖"; font.pixelSize: 22; color: Theme.text }
            }
            Entry {
                label: "Pan"; hint: "Drag to move the view (H). Two-finger scroll and right-drag also pan."
                active: root.app.tool === "pan"
                onActivated: root.app.tool = active ? "select" : "pan"
                Text { anchors.centerIn: parent; text: "✥"; font.pixelSize: 22; color: Theme.text }
            }
            Entry {
                id: cableEntry
                label: root.cableLabels[root.app.cableType]
                hint: root.app.cableType === "auto"
                      ? "Click one device, then another: the right cable is chosen for you (C)"
                      : "Click one device, then another, to connect them with this cable (C)"
                active: root.app.tool === "cable"
                hasMenu: true
                onActivated: root.app.tool = active ? "select" : "cable"
                onMenuRequested: root.openChooser(cableEntry, [
                    { id: "auto", name: "Automatic", description: "Picks the cable the two ports need" },
                    { id: "straight", name: "Copper straight-through", description: "Unlike devices: PC or router to switch or hub" },
                    { id: "cross", name: "Copper crossover", description: "Like devices: switch to switch, PC to PC or router" },
                    { id: "fiber", name: "Fibre", description: "Between fibre ports" },
                    { id: "serial", name: "Serial", description: "Between router serial ports (needs a serial module)" }
                ], root.app.cableType, id => { root.app.cableType = id; root.app.tool = "cable" })
                Rectangle {
                    anchors.centerIn: parent; width: 28; height: 2.5; radius: 1; rotation: -35
                    color: root.app.cableType === "auto" ? Theme.text : Theme.cableColor(root.app.cableType)
                    Rectangle { width: 8; height: 8; radius: 4; color: Theme.ok; anchors.verticalCenter: parent.verticalCenter; x: -4 }
                    Rectangle { width: 8; height: 8; radius: 4; color: Theme.ok; anchors.verticalCenter: parent.verticalCenter; x: parent.width - 4 }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.margins: 4; Layout.leftMargin: 8; Layout.rightMargin: 8; height: 1; color: Theme.border }

            DeviceEntry { model: "PC-PT"; label: "PC" }
            DeviceEntry { model: "Laptop-PT"; label: "Laptop" }
            DeviceEntry { model: "Server-PT"; label: "Server" }

            Rectangle { Layout.fillWidth: true; Layout.margins: 4; Layout.leftMargin: 8; Layout.rightMargin: 8; height: 1; color: Theme.border }

            DeviceEntry { model: "Hub-PT"; label: "Hub" }
            DeviceEntry {
                id: switchEntry
                model: root.switchModel; label: root.shortName(model)
                hasMenu: true
                onMenuRequested: root.openChooser(switchEntry, root.familyModels("Switches"), root.switchModel,
                                                  id => { root.switchModel = id; root.app.startPlacing(id) })
            }
            DeviceEntry {
                id: l3SwitchEntry
                model: root.l3SwitchModel; label: "L3 " + root.shortName(model)
                hasMenu: true
                onMenuRequested: root.openChooser(l3SwitchEntry, root.familyModels("Multilayer switches"), root.l3SwitchModel,
                                                  id => { root.l3SwitchModel = id; root.app.startPlacing(id) })
            }
            DeviceEntry { model: "AccessPoint-PT"; label: "Access pt" }
            DeviceEntry {
                id: routerEntry
                model: root.routerModel; label: root.shortName(model)
                hasMenu: true
                onMenuRequested: root.openChooser(routerEntry, root.familyModels("Routers"), root.routerModel,
                                                  id => { root.routerModel = id; root.app.startPlacing(id) })
            }

            Rectangle { Layout.fillWidth: true; Layout.margins: 4; Layout.leftMargin: 8; Layout.rightMargin: 8; height: 1; color: Theme.border }

            Entry {
                label: "Box"; hint: "Draw a coloured box behind your devices, e.g. around a subnet (B)"
                active: root.app.tool === "box"
                onActivated: root.app.tool = active ? "select" : "box"
                Rectangle {
                    anchors.centerIn: parent; width: 28; height: 20; radius: 4
                    color: Qt.alpha(root.app.annotationColor, 0.15); border.color: root.app.annotationColor; border.width: 1.5
                }
            }
            Entry {
                label: "Text"; hint: "Add a text note (T)"
                active: root.app.tool === "text"
                onActivated: root.app.tool = active ? "select" : "text"
                Text { anchors.centerIn: parent; text: "T"; font.pixelSize: 22; font.weight: Font.DemiBold; color: root.app.annotationColor }
            }
        }
    }
}
