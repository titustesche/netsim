import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The left rail: tools and device categories. Clicking a category opens a flyout beside the
// rail listing its models; click a model, then click the canvas (each click places one), or
// drag a model onto the canvas to place a single device.
Rectangle {
    id: root
    required property var app
    width: 84
    color: Theme.surface

    // Emitted while a device is dragged out of the palette (scene coordinates).
    signal dragMoved(string model, point scenePos)
    signal dragDropped(string model, point scenePos)
    signal dragCancelled()

    // Category whose flyout is open: a `topology.categories` id or "connections"; "" = closed.
    property string openCategory: ""
    function closeFlyout() { openCategory = "" }
    // Width of the canvas the open flyout covers.
    readonly property real flyoutWidth: flyout.visible ? flyout.width : 0
    function toggleCategory(id) { openCategory = openCategory === id ? "" : id }

    readonly property var categories: topology.categories
    // Shorter labels where the category's name does not fit under its icon.
    readonly property var tileLabels: ({ "l3switches": "L3 switches" })
    readonly property var cableChoices: [
        { id: "auto", name: "Automatic", description: "Picks the cable the two ports need" },
        { id: "straight", name: "Copper straight-through", description: "Unlike devices: PC or router to switch or hub" },
        { id: "cross", name: "Copper crossover", description: "Like devices: switch to switch, PC to PC or router" },
        { id: "fiber", name: "Fibre", description: "Between fibre ports" },
        { id: "serial", name: "Serial", description: "Between router serial ports (needs a serial module)" }
    ]

    function modelInfo(id) {
        const families = topology.catalog
        for (let f = 0; f < families.length; ++f)
            for (let m = 0; m < families[f].models.length; ++m)
                if (families[f].models[m].id === id)
                    return families[f].models[m]
        return null
    }
    function iconOf(id) { const info = modelInfo(id); return info ? info.icon : "pc" }
    function category(id) {
        for (const c of categories)
            if (c.id === id)
                return c
        return null
    }
    function categoryOf(model) {
        for (const c of categories)
            if (c.models.some(m => m.id === model))
                return c.id
        return ""
    }

    // Model last used from each category, for its tile (this session only).
    property var lastUsed: ({})
    function noteUsed(model) {
        const c = categoryOf(model)
        if (c === "" || lastUsed[c] === model)
            return
        const used = Object.assign({}, lastUsed)
        used[c] = model
        lastUsed = used
    }
    function tileModel(categoryId) {
        if (lastUsed[categoryId])
            return lastUsed[categoryId]
        const c = category(categoryId)
        return c && c.models.length > 0 ? c.models[0].id : ""
    }
    // "3 = 2911, 4 = …" for a category's tooltip.
    function categoryKeys(categoryId) {
        const keys = uiSettings.shortcuts
        const c = category(categoryId)
        if (!c)
            return ""
        const parts = []
        for (const m of c.models)
            for (const k in keys)
                if (keys[k] === m.id)
                    parts.push(k + " = " + m.name)
        return parts.join(", ")
    }
    // True when a scene point lies on the open flyout (a drop there places nothing).
    function flyoutContainsScene(scenePos) {
        if (!flyout.visible)
            return false
        const p = flyout.mapFromItem(null, scenePos.x, scenePos.y)
        return p.x >= 0 && p.y >= 0 && p.x < flyout.width && p.y < flyout.height
    }

    // For the developer scripts.
    readonly property alias flyoutList: list
    readonly property alias rail: railFlick
    readonly property alias rowMenu: rowMenu

    // Right-click on a model in the flyout.
    Menu {
        id: rowMenu
        popupType: Popup.Item // themed, and a native menu would block the headless checks
        property string model: ""
        property string modelName: ""
        readonly property string key: { uiSettings.shortcuts; return model !== "" ? uiSettings.shortcutFor(model) : "" }
        MenuItem {
            text: rowMenu.key !== "" ? "Change shortcut (" + rowMenu.key + ")…" : "Assign shortcut…"
            onTriggered: root.app.editShortcut(rowMenu.model, rowMenu.modelName)
        }
        MenuItem {
            text: "Remove shortcut"
            enabled: rowMenu.key !== ""
            onTriggered: uiSettings.clearShortcut(rowMenu.model)
        }
        MenuSeparator { }
        MenuItem { text: "All device shortcuts…"; onTriggered: root.app.openShortcutsDialog() }
    }

    Connections {
        target: root.app
        function onToolChanged() {
            const tool = root.app.tool
            if (tool === "select" || tool === "pan" || tool === "box" || tool === "text")
                root.closeFlyout()
            else if (tool === "cable" && root.openCategory !== "connections")
                root.closeFlyout() // a device category's flyout; the Connections one stays
            else if (tool === "place")
                root.noteUsed(root.app.placeModel)
        }
        function onPlaceModelChanged() {
            if (root.app.tool === "place")
                root.noteUsed(root.app.placeModel)
        }
    }

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }

    // Click, or drag `dragModel` (when set) onto the canvas. The surrounding list or rail
    // never takes over a drag (it scrolls with the wheel or its scroll bar instead).
    // A right-click emits `contextRequested`.
    component DragArea: MouseArea {
        id: area
        property string dragModel: ""
        signal activated()
        signal contextRequested(point pos)
        hoverEnabled: true
        preventStealing: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        property bool dragging: false
        property point start
        onPressed: mouse => {
            start = Qt.point(mouse.x, mouse.y)
            dragging = false
            if (mouse.button === Qt.RightButton)
                area.contextRequested(start)
        }
        onPositionChanged: mouse => {
            if (!pressed || dragModel === "" || !(pressedButtons & Qt.LeftButton))
                return
            if (!dragging && Math.hypot(mouse.x - start.x, mouse.y - start.y) > 6)
                dragging = true
            if (dragging)
                root.dragMoved(dragModel, mapToItem(null, mouse.x, mouse.y))
        }
        onReleased: mouse => {
            if (mouse.button !== Qt.LeftButton)
                return
            if (dragging) {
                dragging = false
                root.dragDropped(dragModel, mapToItem(null, mouse.x, mouse.y))
            } else {
                area.activated()
            }
        }
        onCanceled: { dragging = false; root.dragCancelled() }
    }

    // A cable drawn as a short line between two ports.
    component CableGlyph: Item {
        property string cable: "auto"
        width: 28; height: 28
        Rectangle {
            anchors.centerIn: parent; width: 28; height: 2.5; radius: 1; rotation: -35
            color: parent.cable === "auto" ? Theme.text : Theme.cableColor(parent.cable)
            Rectangle { width: 8; height: 8; radius: 4; color: Theme.ok; anchors.verticalCenter: parent.verticalCenter; x: -4 }
            Rectangle { width: 8; height: 8; radius: 4; color: Theme.ok; anchors.verticalCenter: parent.verticalCenter; x: parent.width - 4 }
        }
    }

    component Entry: Rectangle {
        id: entry
        property bool active: false
        property bool opensFlyout: false
        property string label
        property string hint
        property alias dragModel: area.dragModel   // non-empty: can be dragged onto the canvas
        signal activated()
        default property alias content: holder.data

        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 7
        implicitHeight: 50
        radius: Theme.radius
        color: active ? Qt.alpha(Theme.accent, 0.18) : area.containsMouse ? Theme.surfaceAlt : "transparent"
        border.width: active ? 1 : 0
        border.color: Theme.accent

        // Drawn through a layer: the icons' curve renderer ignores the rail's clip when it scrolls.
        Item { id: holder; width: 28; height: 28; anchors.horizontalCenter: parent.horizontalCenter; y: 4; layer.enabled: true; layer.smooth: true }
        // Opens a flyout
        Text {
            visible: entry.opensFlyout
            anchors.right: parent.right
            anchors.rightMargin: 3
            y: 10
            text: "›"
            color: Theme.textMuted
            font.pixelSize: 13
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 3
            width: parent.width - 2
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: entry.label
            color: Theme.text
            font.pixelSize: Theme.smallFont
        }
        DragArea { id: area; anchors.fill: parent; onActivated: entry.activated() }
        ToolTip.visible: area.containsMouse && !area.pressed && entry.hint !== ""
        ToolTip.delay: 700
        ToolTip.text: entry.hint
    }

    component Separator: Rectangle {
        Layout.fillWidth: true; Layout.margins: 4; Layout.leftMargin: 8; Layout.rightMargin: 8
        height: 1; color: Theme.border
    }

    Flickable {
        id: railFlick
        anchors.fill: parent
        anchors.topMargin: 8
        contentHeight: column.implicitHeight + 12
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }

        ColumnLayout {
            id: column
            width: root.width
            spacing: 2

            Entry {
                label: "Select"; hint: "Click to select, drag on empty space to select several, Shift adds (V)"
                active: root.app.tool === "select"
                onActivated: { root.app.tool = "select"; root.closeFlyout() }
                Text { anchors.centerIn: parent; text: "↖"; font.pixelSize: 22; color: Theme.text }
            }
            Entry {
                label: "Pan"; hint: "Drag to move the view (H). Two-finger scroll and right-drag also pan."
                active: root.app.tool === "pan"
                onActivated: { root.app.tool = active ? "select" : "pan"; root.closeFlyout() }
                Text { anchors.centerIn: parent; text: "✥"; font.pixelSize: 22; color: Theme.text }
            }

            Separator { }

            Repeater {
                model: root.categories
                Entry {
                    id: tile
                    required property var modelData
                    readonly property string shownModel: root.tileModel(modelData.id)
                    readonly property string keys: root.categoryKeys(modelData.id)
                    label: root.tileLabels[modelData.id] || modelData.label
                    hint: modelData.label + ": click to choose a model, or drag this one onto the canvas"
                          + (keys !== "" ? "\nKeys: " + keys : "")
                    opensFlyout: true
                    active: root.openCategory === modelData.id
                            || (root.app.tool === "place" && root.categoryOf(root.app.placeModel) === modelData.id)
                    dragModel: shownModel
                    onActivated: root.toggleCategory(modelData.id)
                    DeviceIcon { anchors.fill: parent; kind: root.iconOf(tile.shownModel) }
                }
            }
            Entry {
                label: "Connections"
                hint: "Cables: click to choose a type, then click one device and another (C starts the cable)"
                opensFlyout: true
                active: root.openCategory === "connections" || root.app.tool === "cable"
                onActivated: root.toggleCategory("connections")
                CableGlyph { anchors.centerIn: parent; cable: root.app.cableType }
            }

            Separator { }

            Entry {
                label: "Box"; hint: "Draw a coloured box behind your devices, e.g. around a subnet (B)"
                active: root.app.tool === "box"
                onActivated: { root.app.tool = active ? "select" : "box"; root.closeFlyout() }
                Rectangle {
                    anchors.centerIn: parent; width: 28; height: 20; radius: 4
                    color: Qt.alpha(root.app.annotationColor, 0.15); border.color: root.app.annotationColor; border.width: 1.5
                }
            }
            Entry {
                label: "Text"; hint: "Add a text note (T)"
                active: root.app.tool === "text"
                onActivated: { root.app.tool = active ? "select" : "text"; root.closeFlyout() }
                Text { anchors.centerIn: parent; text: "T"; font.pixelSize: 22; font.weight: Font.DemiBold; color: root.app.annotationColor }
            }
        }
    }

    // ---- flyout: the open category's models, overlaying the canvas ----
    Rectangle {
        id: flyout
        readonly property bool cables: root.openCategory === "connections"
        readonly property var entry: cables ? null : root.category(root.openCategory)
        visible: root.openCategory !== ""
        x: root.width
        width: 240
        height: root.height
        color: Theme.surface

        // Keeps clicks, hover and wheel turns on the panel from reaching the canvas below.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: wheel => wheel.accepted = true
        }
        // Edge and a soft shadow on the canvas
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
        Rectangle {
            x: parent.width; width: 8; height: parent.height
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: Qt.alpha("black", Theme.dark ? 0.35 : 0.10) }
                GradientStop { position: 1; color: "transparent" }
            }
        }

        Item {
            id: header
            width: parent.width
            height: 60
            Text {
                x: 14; y: 12
                width: parent.width - 52
                elide: Text.ElideRight
                text: flyout.cables ? "Connections" : flyout.entry ? flyout.entry.label : ""
                color: Theme.text
                font.pixelSize: Theme.fontSize + 1
                font.weight: Font.DemiBold
            }
            Text {
                x: 14; y: 33
                width: parent.width - 28
                elide: Text.ElideRight
                text: flyout.cables ? "Click one device, then another" : "Click one, then click the canvas"
                color: Theme.textMuted
                font.pixelSize: Theme.smallFont
            }
            Rectangle {
                anchors.right: parent.right; anchors.rightMargin: 10
                y: 9; width: 24; height: 24; radius: 4
                color: closeArea.containsMouse ? Theme.surfaceAlt : "transparent"
                Text { anchors.centerIn: parent; text: "✕"; color: Theme.textMuted; font.pixelSize: 12 }
                MouseArea { id: closeArea; anchors.fill: parent; hoverEnabled: true; onClicked: root.closeFlyout() }
                ToolTip.visible: closeArea.containsMouse; ToolTip.delay: 500; ToolTip.text: "Close (Esc)"
            }
            Rectangle { anchors.bottom: parent.bottom; x: 8; width: parent.width - 16; height: 1; color: Theme.border }
        }

        ListView {
            id: list
            anchors.top: header.bottom
            anchors.bottom: parent.bottom
            width: parent.width - 1
            topMargin: 4
            bottomMargin: 6
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: flyout.cables ? root.cableChoices : flyout.entry ? flyout.entry.models : []
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                id: row
                required property var modelData
                readonly property bool cable: flyout.cables
                readonly property string key: { uiSettings.shortcuts; return cable ? "" : uiSettings.shortcutFor(modelData.id) }
                readonly property bool current: cable ? root.app.tool === "cable" && root.app.cableType === modelData.id
                                                      : root.app.tool === "place" && root.app.placeModel === modelData.id
                x: 6
                width: list.width - 12
                height: 54
                radius: Theme.radius
                color: current ? Qt.alpha(Theme.accent, 0.18) : rowArea.containsMouse ? Theme.surfaceAlt : "transparent"
                border.width: current ? 1 : 0
                border.color: Theme.accent

                Item {
                    id: glyph
                    x: 8; width: 30; height: 30
                    anchors.verticalCenter: parent.verticalCenter
                    layer.enabled: true // see Entry: keeps the icon inside the list's clip
                    layer.smooth: true
                    DeviceIcon { anchors.fill: parent; visible: !row.cable; kind: row.cable ? "pc" : row.modelData.icon }
                    CableGlyph { anchors.centerIn: parent; visible: row.cable; cable: row.modelData.id }
                }
                Column {
                    x: glyph.x + glyph.width + 10
                    width: row.width - x - 8
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 1
                    Item {
                        width: parent.width
                        height: nameText.implicitHeight
                        Text {
                            id: nameText
                            width: parent.width - (badge.visible ? badge.width + 6 : 0)
                            elide: Text.ElideRight
                            text: row.modelData.name
                            color: Theme.text
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.Medium
                        }
                        // Device shortcut
                        Rectangle {
                            id: badge
                            visible: row.key !== ""
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.max(18, keyText.implicitWidth + 8); height: 17; radius: 4
                            color: Theme.surfaceAlt
                            border.color: Theme.border; border.width: 1
                            Text { id: keyText; anchors.centerIn: parent; text: row.key; color: Theme.textMuted; font.pixelSize: 10; font.weight: Font.Medium }
                        }
                    }
                    Text {
                        id: descText
                        width: parent.width
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        text: row.modelData.description
                        color: Theme.textMuted
                        font.pixelSize: Theme.smallFont
                    }
                }
                DragArea {
                    id: rowArea
                    anchors.fill: parent
                    dragModel: row.cable ? "" : row.modelData.id
                    onContextRequested: pos => {
                        if (row.cable)
                            return
                        rowMenu.model = row.modelData.id
                        rowMenu.modelName = row.modelData.name
                        rowMenu.popup(rowArea, pos.x, pos.y)
                    }
                    onActivated: {
                        if (row.cable) {
                            root.app.cableType = row.modelData.id
                            root.app.tool = "cable"
                        } else {
                            root.app.startPlacing(row.modelData.id)
                        }
                    }
                }
                ToolTip.visible: rowArea.containsMouse && !rowArea.pressed && descText.truncated
                ToolTip.delay: 700
                ToolTip.text: row.modelData.description
            }
        }
    }
}
