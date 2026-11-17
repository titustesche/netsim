import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Cable quick-add: a cable finished on empty canvas lists the devices that can be placed at
// that spot and cabled to the first device. Typing filters, Up/Down move, Enter chooses,
// Esc cancels. Models that cannot take the cable are shown greyed out with the reason.
Popup {
    id: root
    required property var app
    required property Item workspace

    // Where the new device goes (world coordinates), the device the cable starts at, the cable type.
    property point worldPos
    property int fromId: -1
    property string cable: "auto"
    // Set before opening: Esc also lets go of the first device (a dragged cable is cancelled
    // as a whole; after click-click the first device stays chosen).
    property bool clearOnCancel: false
    // Why nothing at all can be connected ("" = the list is shown).
    property string problem: ""
    property var options: ({}) // model id -> {ok, reason}
    property string query: ""
    property int current: -1 // index into `entries` of the highlighted model

    readonly property alias searchField: search
    readonly property bool listShown: problem === ""
    readonly property string currentModel: current >= 0 && current < entries.length ? entries[current].id : ""
    readonly property var shownModels: entries.filter(e => !e.header).map(e => e.id)
    function option(id) { return options[id] || null }

    // Category headers and models in sidebar order, filtered by every word of the query
    // (model id, display name or category).
    readonly property var entries: {
        const terms = query.toLowerCase().split(/\s+/).filter(t => t !== "")
        const list = []
        for (const c of topology.categories) {
            const models = c.models.filter(m => {
                const text = (m.id + " " + m.name + " " + c.label).toLowerCase()
                return terms.every(t => text.includes(t))
            })
            if (models.length === 0)
                continue
            list.push({ header: true, id: "", label: c.label })
            for (const m of models) {
                const o = options[m.id]
                list.push({ header: false, id: m.id, name: m.name, description: m.description, icon: m.icon,
                            ok: !!o && o.ok, reason: o ? o.reason : "" })
            }
        }
        return list
    }
    onEntriesChanged: current = step(-1, 1)

    // Next choosable entry after `from` in direction `dir`; `from` itself if there is none.
    function step(from, dir) {
        for (let i = from + dir; i >= 0 && i < entries.length; i += dir)
            if (!entries[i].header && entries[i].ok)
                return i
        return from >= 0 && from < entries.length && entries[from].ok ? from : -1
    }
    function moveCurrent(dir) {
        current = step(current, dir)
        if (current >= 0)
            list.positionViewAtIndex(current, ListView.Contain)
    }

    function openAt(pos, fromDeviceId, cableType) {
        worldPos = pos
        fromId = fromDeviceId
        cable = cableType
        const result = topology.quickAddOptions(fromDeviceId, cableType)
        const map = {}
        for (const m of result.models)
            map[m.id] = m
        options = map
        problem = result.problem
        search.text = ""
        query = ""
        current = step(-1, 1)
        list.positionViewAtBeginning()
        const local = workspace.fromWorld(pos)
        anchorPoint = workspace.mapToItem(parent, local.x, local.y)
        // The top is chosen for the unfiltered list, so filtering shrinks the popup in place.
        topY = Math.min(anchorPoint.y - 28, parent.height - Math.min(fullHeight, room) - 8)
        open()
    }
    function choose(index) {
        if (!listShown || index < 0 || index >= entries.length || entries[index].header || !entries[index].ok)
            return
        const model = entries[index].id
        closeQuietly()
        workspace.forceActiveFocus()
        const result = topology.quickAdd(fromId, model, worldPos.x, worldPos.y, cable)
        if (result.error !== "") {
            app.toast(result.error)
            return
        }
        app.cableFromId = -1 // as after a normal connection; the cable tool stays active
        app.selectDevice(result.id)
    }
    // Closes for a reason of our own; a close nobody asked for is a press outside (see onClosed).
    property bool expectClose: false
    function closeQuietly() {
        if (visible)
            expectClose = true
        close()
    }
    function cancel() {
        closeQuietly()
        workspace.forceActiveFocus()
        if (clearOnCancel)
            app.cableFromId = -1
    }
    function handleKey(event) {
        switch (event.key) {
        case Qt.Key_Escape: cancel(); break
        case Qt.Key_Return:
        case Qt.Key_Enter: choose(current); break
        case Qt.Key_Up: moveCurrent(-1); break
        case Qt.Key_Down: moveCurrent(1); break
        default: return
        }
        event.accepted = true
    }
    function isNavigationKey(key) {
        return key === Qt.Key_Escape || key === Qt.Key_Return || key === Qt.Key_Enter || key === Qt.Key_Up || key === Qt.Key_Down
    }

    // The drop point in the popup's parent; the popup sits beside it, inside the window.
    property point anchorPoint
    property real topY: 0
    readonly property real room: parent ? parent.height - 16 : 400
    readonly property real listMax: 340
    // Height with the unfiltered list.
    // (Text sizes, not the Column's: a positioner measures only when it is first shown.)
    readonly property real fullHeight: title.implicitHeight + heading.spacing + subtitle.implicitHeight + 18
                                       + (listShown ? search.implicitHeight + 6 + listMax : problemBox.Layout.preferredHeight + 4)
    x: {
        const w = parent ? parent.width : 0
        return anchorPoint.x + 18 + width <= w - 8 ? anchorPoint.x + 18 : Math.max(8, anchorPoint.x - 18 - width)
    }
    y: Math.max(8, Math.min(topY, (parent ? parent.height : 0) - height - 8))
    width: 300
    height: Math.min(implicitHeight, room)
    padding: 0
    focus: true
    // Esc is handled by the focused item: the window's Esc shortcut must not also see it.
    closePolicy: Popup.CloseOnPressOutside
    onClosed: {
        if (expectClose) {
            expectClose = false
            return
        }
        // Dismissed by a press outside: the click that follows must not reopen the popup.
        if (clearOnCancel)
            app.cableFromId = -1
        app.swallowCanvasClick()
    }
    onOpened: {
        (listShown ? search : problemBox).forceActiveFocus()
        if (current >= 0)
            list.positionViewAtIndex(current, ListView.Contain) // the first model that fits may be far down
    }

    background: Rectangle {
        radius: Theme.radius + 2
        color: Theme.surface
        border.color: Theme.border
        border.width: 1
    }

    contentItem: ColumnLayout {
        spacing: 0

        Column {
            id: heading
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.topMargin: 10
            Layout.bottomMargin: 8
            spacing: 2
            Text {
                id: title
                width: parent.width
                elide: Text.ElideRight
                text: {
                    const d = root.fromId >= 0 ? topology.device(root.fromId) : null
                    return "Add a device cabled to " + (d ? d.name : "")
                }
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
            }
            Text {
                id: subtitle
                width: parent.width
                elide: Text.ElideRight
                text: {
                    const types = topology.cableTypes
                    for (const t of types)
                        if (t.id === root.cable)
                            return t.name + (root.cable === "auto" ? " cable" : "")
                                   + (root.listShown ? " — Enter places, Esc cancels" : " — Esc closes")
                    return ""
                }
                color: Theme.textMuted
                font.pixelSize: Theme.smallFont
            }
        }

        Field {
            id: search
            visible: root.listShown
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            monospace: false
            placeholderText: "Search devices"
            onTextChanged: root.query = text
            Keys.onShortcutOverride: event => event.accepted = root.isNavigationKey(event.key)
            Keys.onPressed: event => root.handleKey(event)
        }

        // Shown instead of the list when the first device cannot take the cable at all.
        Item {
            id: problemBox
            visible: !root.listShown
            Layout.fillWidth: true
            Layout.preferredHeight: problemText.implicitHeight + 24
            Layout.bottomMargin: 4
            Keys.onShortcutOverride: event => event.accepted = true // nothing else may act while this has focus
            Keys.onPressed: event => root.handleKey(event)
            Rectangle {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                radius: Theme.radius
                color: Qt.alpha(Theme.warn, 0.12)
                border.color: Qt.alpha(Theme.warn, 0.5)
                border.width: 1
                Text {
                    id: problemText
                    anchors.verticalCenter: parent.verticalCenter
                    x: 10
                    width: parent.width - 20
                    wrapMode: Text.WordWrap
                    text: root.problem.length > 0 ? root.problem.charAt(0).toUpperCase() + root.problem.slice(1) + "." : ""
                    color: Theme.text
                    font.pixelSize: 12
                }
            }
        }

        Text {
            visible: root.listShown && root.entries.length === 0
            Layout.fillWidth: true
            Layout.margins: 12
            wrapMode: Text.WordWrap
            text: "No device matches “" + root.query + "”"
            color: Theme.textMuted
            font.pixelSize: 12
        }

        ListView {
            id: list
            visible: root.listShown && root.entries.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(contentHeight + bottomMargin, root.listMax)
            Layout.topMargin: 6
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            bottomMargin: 6
            model: root.entries
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                id: row
                required property var modelData
                required property int index
                readonly property bool highlighted: index === root.current
                width: list.width
                height: modelData.header ? 26 : 40

                Text {
                    visible: row.modelData.header
                    x: 14
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 4
                    text: row.modelData.header ? row.modelData.label.toUpperCase() : ""
                    color: Theme.textMuted
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.6
                }

                Rectangle {
                    visible: !row.modelData.header
                    x: 6
                    width: parent.width - 12
                    height: parent.height
                    radius: Theme.radius
                    color: row.highlighted ? Qt.alpha(Theme.accent, 0.18)
                         : rowArea.containsMouse && row.modelData.ok ? Theme.surfaceAlt : "transparent"
                    border.width: row.highlighted ? 1 : 0
                    border.color: Theme.accent

                    Item {
                        id: glyph
                        x: 8; width: 24; height: 24
                        anchors.verticalCenter: parent.verticalCenter
                        opacity: row.modelData.ok ? 1 : 0.35
                        layer.enabled: true // keeps the icon inside the list's clip
                        layer.smooth: true
                        DeviceIcon { anchors.fill: parent; kind: row.modelData.header ? "pc" : row.modelData.icon }
                    }
                    Column {
                        x: glyph.x + glyph.width + 10
                        width: parent.width - x - 8
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            text: row.modelData.header ? "" : row.modelData.name
                            color: row.modelData.ok ? Theme.text : Theme.textMuted
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.Medium
                        }
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            text: row.modelData.header ? "" : row.modelData.ok ? row.modelData.description : row.modelData.reason
                            color: Theme.textMuted
                            opacity: row.modelData.ok ? 1 : 0.8
                            font.pixelSize: Theme.smallFont
                        }
                    }
                    MouseArea {
                        id: rowArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: row.modelData.ok ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onEntered: if (row.modelData.ok) root.current = row.index
                        onClicked: root.choose(row.index)
                    }
                    ToolTip.visible: rowArea.containsMouse && !row.modelData.ok
                    ToolTip.delay: 400
                    ToolTip.text: row.modelData.header ? "" : "Cannot take this cable: " + row.modelData.reason
                }
            }
        }
    }
}
