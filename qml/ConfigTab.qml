import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Form-based configuration of the selected device. Edits apply on Enter or when the
// field loses focus; rejected input shows the reason underneath and is not applied.
// The settings are grouped into sub-tabs of collapsible cards; only the sub-tabs and cards
// that apply to the device are shown. The chosen sub-tab is remembered per device kind.
Item {
    id: root
    property var device: null
    readonly property string kind: device ? device.kind : ""
    readonly property bool canRoute: device ? device.canRoute : false
    readonly property bool hasMacTable: device ? device.hasMacTable : false
    // Everything with an IP stack: computers, routers and switches (management address).
    readonly property bool hasArp: kind === "pc" || canRoute || kind === "switch"
    // Devices whose ports are listed compactly: switches, hubs, layer 3 switches.
    readonly property bool portList: kind === "switch" || kind === "hub" || kind === "l3switch"
    // Ports NetSim keeps but does not simulate: all of a placeholder's, a router's console, ...
    readonly property var otherPorts: device ? device.interfaces.filter(i => i.media === "other") : []
    signal failed(string message)
    property bool showAllPorts: false

    // ---------- Sub-tabs ----------
    readonly property var tabOrder: ["General", "Interfaces", "Routing", "VLANs", "Services", "Tables"]
    readonly property var cards: [placeholderCard, modulesCard,
        networkCard, interfacesCard, portsCard, otherPortsCard, vlanInterfacesCard,
        routesCard, routingCard, vlansCard, dhcpCard, wifiCard, arpCard, macCard]
    // Sub-tabs with at least one card that applies to the device, in tabOrder.
    readonly property var availableTabs: tabOrder.filter(t => cards.some(c => c.tab === t && c.applies))
    // What the user chose (or what was carried over from the previous device).
    property string selectedTab: ""
    readonly property string shownTab: availableTabs.indexOf(selectedTab) >= 0 ? selectedTab
                                       : availableTabs.length > 0 ? availableTabs[0] : ""

    function chooseTab(tab) {
        selectedTab = tab
        if (kind !== "")
            uiSettings.setConfigTab(kind, tab)
    }
    // A newly selected device shows the sub-tab remembered for its kind; with nothing remembered
    // it keeps the sub-tab shown before. Either way, if the device lacks that sub-tab, shownTab
    // falls back to the first visible one.
    function resolveTab() {
        if (!device)
            return
        const remembered = uiSettings.configTab(kind)
        selectedTab = remembered !== "" ? remembered : shownTab
    }
    // Later, so that the cards' bindings have caught up with the new device.
    onDeviceChanged: Qt.callLater(resolveTab)
    Component.onCompleted: resolveTab()
    onShownTabChanged: flick.contentY = 0

    // One card of the panel: `tab` is the sub-tab it belongs to; `applies` says whether
    // the selected device has it.
    component Section: CollapsibleCard {
        property string tab: ""
        property bool applies: false
        kind: root.kind
        visible: applies && root.shownTab === tab
    }

    Timer {
        interval: 700; repeat: true
        running: root.visible && root.device !== null
        onTriggered: root.device.refreshTables()
    }

    component ErrorText: Text {
        Layout.fillWidth: true
        visible: text !== ""
        color: Theme.bad
        font.pixelSize: Theme.smallFont
        wrapMode: Text.WordWrap
    }
    component StatusPill: Rectangle {
        property bool adminUp
        property bool operUp
        property bool connected
        implicitWidth: pillText.implicitWidth + 14
        implicitHeight: 20
        radius: 10
        color: Qt.alpha(operUp ? Theme.ok : !adminUp ? Theme.textMuted : Theme.bad, 0.18)
        Text {
            id: pillText
            anchors.centerIn: parent
            font.pixelSize: 10
            font.weight: Font.Medium
            color: parent.operUp ? Theme.ok : !parent.adminUp ? Theme.textMuted : Theme.bad
            text: parent.operUp ? "up" : !parent.adminUp ? "disabled" : parent.connected ? "down — check far end or cable" : "down — no cable"
        }
    }

    // IP address + mask editor for one interface.
    component AddressEditor: ColumnLayout {
        id: editor
        property var iface: null
        property string error: ""
        // Shown but not editable: the address comes from a DHCP server.
        property bool locked: false
        onLockedChanged: error = ""
        spacing: 4

        function sync() {
            if (!iface)
                return
            if (!ipField.activeFocus)
                ipField.text = iface.ip
            if (!maskField.activeFocus)
                maskField.text = iface.mask
        }
        onIfaceChanged: sync()

        function revert() {
            error = ""
            ipField.text = iface ? iface.ip : ""
            maskField.text = iface ? iface.mask : ""
            root.forceActiveFocus()
        }
        function classfulMask(ip) {
            const first = parseInt(ip.split(".")[0])
            return first < 128 ? "255.0.0.0" : first < 192 ? "255.255.0.0" : "255.255.255.0"
        }
        function commit() {
            if (!iface || !root.device || locked)
                return
            let ip = ipField.text.trim()
            let mask = maskField.text.trim()
            // "10.0.0.1/24" typed into the address field
            const slash = ip.indexOf("/")
            if (slash > 0) {
                mask = ip.slice(slash)
                ip = ip.slice(0, slash)
            }
            if (ip === iface.ip && (mask === iface.mask || mask === "/" + iface.prefix) && slash < 0) {
                error = ""
                return
            }
            if (ip !== "" && mask === "")
                mask = classfulMask(ip)
            error = root.device.setAddress(iface.name, ip, mask)
            if (error === "") {
                // Show the normalised values ("10.0.0.1/24" becomes address + dotted mask),
                // even in the field that still has focus.
                ipField.text = iface.ip
                maskField.text = iface.mask
            }
        }

        RowLayout {
            spacing: 6
            enabled: !editor.locked
            opacity: editor.locked ? 0.65 : 1
            Field {
                id: ipField
                Layout.fillWidth: true
                Layout.preferredWidth: 150
                placeholderText: "IP address"
                invalid: editor.error !== ""
                onEditingFinished: editor.commit()
                Keys.onEscapePressed: editor.revert()
            }
            Field {
                id: maskField
                Layout.fillWidth: true
                Layout.preferredWidth: 150
                placeholderText: "Mask or /prefix"
                invalid: editor.error !== ""
                onEditingFinished: editor.commit()
                Keys.onEscapePressed: editor.revert()
            }
        }
        ErrorText { text: editor.error }
        Text {
            Layout.fillWidth: true
            visible: editor.iface && editor.iface.subnetInfo !== "" && editor.error === ""
            text: editor.iface ? editor.iface.subnetInfo : ""
            color: Theme.textMuted
            font.pixelSize: Theme.smallFont
            wrapMode: Text.WordWrap
        }
    }

    // Small field for a VLAN number (or list): applies on Enter / focus loss, reverts when rejected.
    component VlanField: Field {
        id: vf
        property string current: ""
        property var apply: null // function(text) -> error string
        implicitWidth: 56
        implicitHeight: 26
        font.pixelSize: 12
        horizontalAlignment: TextInput.AlignHCenter
        onCurrentChanged: if (!activeFocus) text = current
        Component.onCompleted: text = current
        onEditingFinished: {
            if (text.trim() === current || !apply)
                return
            const error = apply(text)
            if (error !== "") {
                root.failed(error)
                text = current
            }
        }
        Keys.onEscapePressed: { text = current; root.forceActiveFocus() }
    }
    // DHCP relay of a routed interface: where to pass on the address requests of its network.
    component HelperField: RowLayout {
        id: helperRow
        property var iface: null
        Layout.fillWidth: true
        spacing: 6
        Text { text: "DHCP relay to"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
        Field {
            id: helperInput
            Layout.fillWidth: true
            implicitHeight: 26; font.pixelSize: 12
            placeholderText: "DHCP server on another network (optional)"
            readonly property string current: helperRow.iface ? helperRow.iface.helper : ""
            onCurrentChanged: if (!activeFocus) text = current
            Component.onCompleted: text = current
            onEditingFinished: {
                if (!helperRow.iface || text.trim() === current)
                    return
                const error = root.device.setHelperAddress(helperRow.iface.name, text)
                if (error !== "") {
                    root.failed(error)
                    text = current
                }
            }
            Keys.onEscapePressed: { text = current; root.forceActiveFocus() }
        }
    }

    // "＋ add" row: a field and a button calling add(text) -> error string.
    component AddRow: RowLayout {
        id: addRow
        property string placeholder: ""
        property string buttonText: "Add"
        property var add: null
        property string error: ""
        property alias extraField: extra
        property string extraPlaceholder: ""
        Layout.fillWidth: true
        spacing: 6
        function submit() {
            error = add ? add(input.text, extra.text) : ""
            if (error === "") { input.text = ""; extra.text = "" }
            else root.failed(error)
        }
        Field { id: input; Layout.preferredWidth: 90; implicitHeight: 26; font.pixelSize: 12; placeholderText: addRow.placeholder; onAccepted: addRow.submit() }
        Field {
            id: extra
            visible: addRow.extraPlaceholder !== ""
            Layout.fillWidth: true; implicitHeight: 26; font.pixelSize: 12; monospace: false
            placeholderText: addRow.extraPlaceholder; onAccepted: addRow.submit()
        }
        Btn { text: addRow.buttonText; implicitHeight: 26; onClicked: addRow.submit() }
        Item { Layout.fillWidth: true; visible: addRow.extraPlaceholder === "" }
    }

    // A box inside a card (one router interface).
    component Card: Rectangle {
        default property alias content: cardColumn.data
        Layout.fillWidth: true
        implicitHeight: cardColumn.implicitHeight + 20
        radius: Theme.radius
        color: Theme.surface
        border.width: 1
        border.color: Theme.border
        ColumnLayout {
            id: cardColumn
            anchors.fill: parent
            anchors.margins: 10
            spacing: 6
        }
    }

    component TableRow: RowLayout {
        property var cells: []
        property bool header: false
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: parent.cells
            Text {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 100
                text: modelData
                color: parent.header ? Theme.textMuted : Theme.text
                font.pixelSize: Theme.smallFont
                font.family: parent.header ? Qt.application.font.family : Theme.mono
                elide: Text.ElideRight
            }
        }
    }

    // A short count for a card header: "3 cabled".
    function cabled(ports) {
        return ports.filter(i => !i.virtual && i.media !== "other" && i.connected).length + " cabled"
    }

    Flow {
        id: tabBar
        x: 12
        y: 8
        width: root.width - 24
        spacing: 4
        Repeater {
            model: root.availableTabs
            Btn {
                required property string modelData
                text: modelData
                implicitHeight: 26
                font.pixelSize: 12
                borderless: true
                checked: root.shownTab === modelData
                onClicked: root.chooseTab(modelData)
            }
        }
    }
    Rectangle {
        id: tabRule
        y: tabBar.y + tabBar.height + 8
        width: root.width
        height: 1
        color: Theme.border
    }

    Flickable {
        id: flick
        anchors.top: tabRule.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        contentWidth: width
        contentHeight: column.implicitHeight + 24
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { }

        ColumnLayout {
            id: column
            x: 14
            y: 10
            width: flick.width - 28
            spacing: 8

            // ---------- General: placeholder notice, modules ----------
            // Placeholder: kept from a Packet Tracer file, not simulated.
            Section {
                id: placeholderCard
                tab: "General"
                title: "Kept from Packet Tracer"
                applies: root.kind === "placeholder"
                Text {
                    Layout.fillWidth: true
                    text: root.device ? root.device.notSimulated : ""
                    color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "NetSim keeps this device, its ports and its cables so that nothing of the Packet Tracer file is lost. "
                          + "It can be renamed, moved and deleted; frames do not reach it."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
            }

            // ---------- PC ----------
            Section {
                id: networkCard
                tab: "Interfaces"
                title: "Network settings"
                applies: root.kind === "pc"
                RowLayout {
                    Text { text: root.kind === "pc" ? root.device.interfaces[0].name : ""; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                    Item { Layout.fillWidth: true }
                    StatusPill {
                        readonly property var i: root.kind === "pc" ? root.device.interfaces[0] : null
                        adminUp: i ? i.adminUp : false; operUp: i ? i.operUp : false; connected: i ? i.connected : false
                    }
                }
                RowLayout {
                    spacing: 8
                    ComboBox {
                        implicitWidth: 190; implicitHeight: 28; font.pixelSize: 12
                        model: ["Static address", "Automatic (DHCP)"]
                        currentIndex: root.kind === "pc" && root.device.dhcpClient ? 1 : 0
                        onActivated: i => root.device.setDhcpClient(i === 1)
                    }
                    Item { Layout.fillWidth: true }
                    Btn {
                        visible: root.kind === "pc" && root.device.dhcpClient
                        text: "Renew"; implicitHeight: 26
                        tip: "Ask the DHCP server again (ipconfig /renew)"
                        onClicked: root.device.renewDhcp()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: root.kind === "pc" && root.device.dhcpClient
                    text: root.kind === "pc" ? root.device.dhcpStatus : ""
                    color: root.kind !== "pc" ? Theme.textMuted
                         : root.device.dhcpState === "bound" ? Theme.ok
                         : root.device.dhcpState === "failed" ? Theme.warn : Theme.textMuted
                    font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
                AddressEditor {
                    Layout.fillWidth: true
                    iface: root.kind === "pc" ? root.device.interfaces[0] : null
                    locked: root.kind === "pc" && root.device.dhcpClient
                }
                Text { text: "Default gateway"; color: Theme.textMuted; font.pixelSize: Theme.smallFont; Layout.topMargin: 4 }
                Field {
                    id: gatewayField
                    enabled: !(root.kind === "pc" && root.device.dhcpClient)
                    opacity: enabled ? 1 : 0.65
                    Layout.fillWidth: true
                    placeholderText: "Router address in this subnet"
                    property string error: ""
                    invalid: error !== ""
                    readonly property string current: root.kind === "pc" ? root.device.gateway : ""
                    onCurrentChanged: if (!activeFocus) text = current
                    Component.onCompleted: text = current
                    onEditingFinished: error = root.kind === "pc" && enabled ? root.device.setGateway(text) : ""
                    Keys.onEscapePressed: { error = ""; text = current; root.forceActiveFocus() }
                }
                ErrorText { text: gatewayField.error }
                Text {
                    text: root.kind === "pc" ? "MAC " + root.device.interfaces[0].mac
                          + (root.device.wireless ? ""
                             : root.device.interfaces[0].peer !== "" ? "  ·  cabled to " + root.device.interfaces[0].peer : "  ·  not cabled") : ""
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                }
            }

            // ---------- Module slots ----------
            Section {
                id: modulesCard
                tab: "General"
                title: root.kind === "pc" ? "Network card" : "Modules"
                applies: root.device !== null && root.device.slots.length > 0
                Text {
                    Layout.fillWidth: true
                    visible: root.kind !== "pc"
                    text: "Slot-in cards add ports, such as serial or fibre. Changing a card unplugs the cables on it."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.device ? root.device.slots.length : 0
                    RowLayout {
                        id: slotRow
                        required property int index
                        readonly property var info: root.device && index < root.device.slots.length ? root.device.slots[index] : null
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            visible: root.kind !== "pc"
                            text: slotRow.info ? "Slot " + slotRow.info.label : ""
                            color: Theme.text; font.pixelSize: Theme.fontSize; Layout.preferredWidth: 48
                        }
                        ComboBox {
                            id: moduleBox
                            Layout.fillWidth: true
                            implicitHeight: 30
                            font.pixelSize: 12
                            // A computer's card slot cannot be empty. A module NetSim does not simulate
                            // is shown as it is and can be removed or replaced like any other.
                            enabled: slotRow.info !== null
                            readonly property var choices: !slotRow.info ? []
                                : (slotRow.info.required ? [] : [{ id: "", label: "Empty" }])
                                      .concat(slotRow.info.unsimulated
                                              ? [{ id: slotRow.info.module, label: slotRow.info.moduleLabel, kept: true }] : [])
                                      .concat(slotRow.info.options.map(o => ({ id: o.id, label: o.id + " — " + o.description })))
                            model: choices
                            textRole: "label"
                            currentIndex: {
                                for (let i = 0; i < choices.length; ++i)
                                    if (slotRow.info && (slotRow.info.unsimulated ? choices[i].kept === true
                                                                                   : choices[i].id === slotRow.info.module))
                                        return i
                                return 0
                            }
                            onActivated: i => {
                                if (choices[i].kept)
                                    return // the module already there
                                const error = root.device.setModule(slotRow.info.slot, choices[i].id)
                                if (error !== "")
                                    root.failed(error)
                            }
                        }
                    }
                }
            }

            // ---------- Wireless ----------
            Section {
                id: wifiCard
                tab: "Services"
                title: "Wireless"
                applies: root.device !== null && root.device.wireless
                readonly property bool isAp: root.kind === "accesspoint"
                property string error: ""
                function apply() {
                    if (!root.device || !root.device.wireless)
                        return
                    error = root.device.setWireless(ssidField.text, keyField.text)
                }
                RowLayout {
                    visible: wifiCard.isAp
                    Switch {
                        implicitHeight: 22; scale: 0.8
                        checked: root.device ? root.device.radioEnabled : false
                        onToggled: root.device.setRadioEnabled(checked)
                    }
                    Text { text: "Radio on"; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                }
                Text { text: wifiCard.isAp ? "Network name (SSID) offered" : "Network name (SSID) to join"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Field {
                    id: ssidField
                    Layout.fillWidth: true
                    monospace: false
                    placeholderText: "e.g. Default"
                    invalid: wifiCard.error !== ""
                    readonly property string current: root.device ? root.device.ssid : ""
                    onCurrentChanged: if (!activeFocus) text = current
                    Component.onCompleted: text = current
                    onEditingFinished: wifiCard.apply()
                }
                Text { text: "Key (leave empty for an open network)"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Field {
                    id: keyField
                    Layout.fillWidth: true
                    placeholderText: "8 to 63 characters"
                    invalid: wifiCard.error !== ""
                    readonly property string current: root.device ? root.device.wirelessKey : ""
                    onCurrentChanged: if (!activeFocus) text = current
                    Component.onCompleted: text = current
                    onEditingFinished: wifiCard.apply()
                }
                ErrorText { text: wifiCard.error }
                RowLayout {
                    visible: wifiCard.isAp
                    spacing: 8
                    Text { text: "Range"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                    Slider {
                        Layout.fillWidth: true
                        from: 50; to: 800; stepSize: 10
                        value: root.device ? root.device.range : 250
                        onMoved: root.device.setRange(value)
                    }
                    Text { text: root.device ? Math.round(root.device.range) : ""; color: Theme.text; font.pixelSize: Theme.smallFont; Layout.preferredWidth: 30 }
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.smallFont
                    color: root.device && root.device.wirelessClients > 0 ? Theme.ok : Theme.textMuted
                    text: !root.device ? ""
                          : wifiCard.isAp ? root.device.wirelessClients + " computer(s) connected. The circle on the canvas shows the range."
                          : root.device.wirelessClients > 0 ? "Connected to " + root.device.interfaces[0].peer.split(" ")[0]
                          : "Not connected: needs an access point in range with this name and key."
                }
            }

            // ---------- Router interfaces ----------
            Section {
                id: interfacesCard
                tab: "Interfaces"
                title: "Interfaces"
                applies: root.kind === "router"
                count: applies ? root.cabled(root.device.interfaces) : ""
                Repeater {
                    model: root.kind === "router" ? root.device.interfaces.length : 0
                    Card {
                        id: ifCard
                        required property int index
                        readonly property var iface: root.device && root.kind === "router" && index < root.device.interfaces.length
                                                     ? root.device.interfaces[index] : null
                        visible: iface !== null && iface.media !== "other" // listed under "Not simulated yet"
                        readonly property bool sub: iface !== null && iface.subinterface
                        // Subinterfaces are indented under their port.
                        Layout.leftMargin: sub ? 18 : 0
                        RowLayout {
                            Switch {
                                id: ifSwitch
                                implicitHeight: 22
                                scale: 0.8
                                checked: ifCard.iface ? ifCard.iface.adminUp : false
                                onToggled: root.device.setAdminUp(ifCard.iface.name, checked)
                                ToolTip.visible: hovered; ToolTip.delay: 600
                                ToolTip.text: checked ? "Enabled (no shutdown)" : "Disabled (shutdown)"
                            }
                            Text { text: ifCard.iface ? ifCard.iface.name : ""; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                            Rectangle {
                                visible: ifCard.sub
                                implicitWidth: vlanChip.implicitWidth + 12; implicitHeight: 20; radius: 10
                                color: Qt.alpha(Theme.accent, 0.18)
                                Text { id: vlanChip; anchors.centerIn: parent; text: ifCard.iface ? "VLAN " + ifCard.iface.vlan : ""; color: Theme.accent; font.pixelSize: 10; font.weight: Font.Medium }
                            }
                            Item { Layout.fillWidth: true }
                            StatusPill {
                                adminUp: ifCard.iface ? ifCard.iface.adminUp : false
                                operUp: ifCard.iface ? ifCard.iface.operUp : false
                                connected: ifCard.sub ? true : (ifCard.iface ? ifCard.iface.connected : false)
                            }
                            Btn {
                                visible: ifCard.sub
                                text: "✕"; implicitHeight: 24; leftPadding: 7; rightPadding: 7; tip: "Remove this subinterface"
                                onClicked: root.device.removeVirtualInterface(ifCard.iface.name)
                            }
                        }
                        AddressEditor { Layout.fillWidth: true; iface: ifCard.iface }
                        HelperField { iface: ifCard.iface; visible: ifCard.iface !== null && ifCard.iface.ip !== "" }
                        AddRow {
                            visible: ifCard.iface !== null && !ifCard.iface.virtual && ifCard.iface.media !== "serial"
                            placeholder: "VLAN"
                            buttonText: "Add VLAN subinterface"
                            add: text => root.device.addSubinterface(ifCard.iface.name, text)
                            ToolTip.visible: false
                        }
                        Text {
                            visible: ifCard.iface && ifCard.iface.peer !== ""
                            text: ifCard.iface ? "Cabled to " + ifCard.iface.peer : ""
                            color: Theme.textMuted; font.pixelSize: Theme.smallFont
                        }
                    }
                }
            }

            // ---------- Static routes ----------
            Section {
                id: routesCard
                tab: "Routing"
                title: "Static routes"
                applies: root.canRoute
                count: applies ? String(root.device.routes.length) : ""
                Text {
                    visible: root.canRoute && root.device.routes.length === 0
                    text: "No static routes. Connected networks are routed automatically."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                    wrapMode: Text.WordWrap; Layout.fillWidth: true
                }
                Repeater {
                    model: root.canRoute ? root.device.routes : []
                    RowLayout {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Rectangle { width: 8; height: 8; radius: 4; color: modelData.active ? Theme.ok : Theme.textMuted
                            ToolTip.visible: dotHover.hovered; ToolTip.text: modelData.active ? "Active" : "Inactive: next hop is not reachable through a connected, enabled interface"
                            HoverHandler { id: dotHover } }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.network + "  via  " + modelData.nextHop
                            color: Theme.text; font.family: Theme.mono; font.pixelSize: 12
                        }
                        Btn { text: "✕"; implicitHeight: 24; leftPadding: 7; rightPadding: 7; tip: "Remove route"; onClicked: root.device.removeRoute(index) }
                    }
                }
                RowLayout {
                    Layout.topMargin: 4
                    spacing: 6
                    Field { id: routeNet; Layout.fillWidth: true; Layout.preferredWidth: 110; placeholderText: "Network"; invalid: routeError.text !== "" }
                    Field { id: routeMask; Layout.fillWidth: true; Layout.preferredWidth: 80; placeholderText: "Mask or /n"; invalid: routeError.text !== "" }
                    Field { id: routeHop; Layout.fillWidth: true; Layout.preferredWidth: 110; placeholderText: "Next hop"; invalid: routeError.text !== ""; onAccepted: addRoute.clicked() }
                }
                ErrorText { id: routeError }
                Btn {
                    id: addRoute
                    text: "Add route"
                    primary: true
                    onClicked: {
                        let net = routeNet.text.trim(), mask = routeMask.text.trim()
                        const slash = net.indexOf("/")
                        if (slash > 0) { mask = net.slice(slash); net = net.slice(0, slash) }
                        routeError.text = root.device.addRoute(net, mask, routeHop.text)
                        if (routeError.text === "") { routeNet.text = ""; routeMask.text = ""; routeHop.text = "" }
                    }
                }
                Text {
                    text: "Tip: use network 0.0.0.0 with mask /0 for a default route."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                }
            }

            // ---------- Layer 3 switch: routing master switch ----------
            Section {
                id: routingCard
                tab: "Routing"
                title: "Routing"
                applies: root.kind === "l3switch"
                RowLayout {
                    Switch {
                        implicitHeight: 22; scale: 0.8
                        checked: root.device ? root.device.ipRouting : false
                        onToggled: root.device.setIpRouting(checked)
                    }
                    Text { text: "IP routing"; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                }
                Text {
                    Layout.fillWidth: true
                    text: "Off by default, as on real hardware. While it is off the switch forwards nothing between its routed ports. "
                          + "Mark a port as Routed under Interfaces to give it an IP address."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
            }

            // ---------- Switch, hub and layer 3 switch ports ----------
            Section {
                id: portsCard
                tab: "Interfaces"
                title: "Ports"
                applies: root.portList
                count: applies ? root.cabled(root.device.interfaces) : ""
                Text {
                    visible: root.kind === "hub"
                    Layout.fillWidth: true
                    text: "A hub has nothing to configure: every frame it receives is repeated out of all other ports."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
                Text {
                    visible: root.portList && !root.showAllPorts
                             && !root.device.interfaces.some(i => !i.virtual && i.media !== "other" && (i.connected || i.routable))
                    text: "No ports are cabled yet."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                }
                Repeater {
                    model: root.portList ? root.device.interfaces.length : 0
                    ColumnLayout {
                        id: portRow
                        required property int index
                        readonly property var iface: root.device && root.portList && index < root.device.interfaces.length
                                                     ? root.device.interfaces[index] : null
                        // Physical ports only; VLAN interfaces have their own section.
                        visible: iface && !iface.virtual && iface.media !== "other"
                                 && (root.showAllPorts || iface.connected || iface.routable || iface.trunk || iface.accessVlan !== 1)
                        Layout.fillWidth: true
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            Switch {
                                implicitHeight: 20; scale: 0.75
                                checked: portRow.iface ? portRow.iface.adminUp : false
                                onToggled: root.device.setAdminUp(portRow.iface.name, checked)
                            }
                            Text { text: portRow.iface ? portRow.iface.shortName : ""; color: Theme.text; font.family: Theme.mono; font.pixelSize: 12; Layout.preferredWidth: 52 }
                            Text {
                                Layout.fillWidth: true
                                text: portRow.iface ? (portRow.iface.media !== "copper" ? portRow.iface.media + "  " : "")
                                                      + (portRow.iface.peer !== "" ? "→ " + portRow.iface.peer : "") : ""
                                color: Theme.textMuted; font.pixelSize: Theme.smallFont; elide: Text.ElideRight
                            }
                            CheckBox {
                                visible: root.kind === "l3switch"
                                text: "Routed"
                                font.pixelSize: Theme.smallFont
                                implicitHeight: 22
                                checked: portRow.iface ? !portRow.iface.switchport : false
                                onToggled: root.device.setSwitchport(portRow.iface.name, !checked)
                                ToolTip.visible: hovered; ToolTip.delay: 600
                                ToolTip.text: "Routed port (no switchport): takes an IP address instead of bridging"
                            }
                            StatusPill {
                                adminUp: portRow.iface ? portRow.iface.adminUp : false
                                operUp: portRow.iface ? portRow.iface.operUp : false
                                connected: portRow.iface ? portRow.iface.connected : false
                            }
                        }
                        // VLAN role of a switchport
                        RowLayout {
                            visible: root.device !== null && root.device.hasVlans && portRow.iface !== null && portRow.iface.switchport
                            Layout.leftMargin: 44
                            spacing: 6
                            ComboBox {
                                implicitWidth: 96; implicitHeight: 26; font.pixelSize: 12
                                model: ["Access", "Trunk"]
                                currentIndex: portRow.iface && portRow.iface.trunk ? 1 : 0
                                onActivated: i => root.device.setPortMode(portRow.iface.name, i === 1 ? "trunk" : "access")
                            }
                            Text { text: portRow.iface && portRow.iface.trunk ? "native" : "VLAN"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                            VlanField {
                                current: portRow.iface ? String(portRow.iface.trunk ? portRow.iface.nativeVlan : portRow.iface.accessVlan) : ""
                                apply: text => portRow.iface.trunk ? root.device.setNativeVlan(portRow.iface.name, text)
                                                                   : root.device.setAccessVlan(portRow.iface.name, text)
                            }
                            Text { visible: portRow.iface !== null && portRow.iface.trunk; text: "allowed"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                            VlanField {
                                visible: portRow.iface !== null && portRow.iface.trunk
                                implicitWidth: 96
                                current: portRow.iface ? portRow.iface.allowedVlans : ""
                                apply: text => root.device.setAllowedVlans(portRow.iface.name, text)
                            }
                            Item { Layout.fillWidth: true }
                        }
                        Loader {
                            Layout.fillWidth: true
                            Layout.leftMargin: 44
                            active: portRow.iface !== null && portRow.iface.routable
                            visible: active
                            sourceComponent: AddressEditor { iface: portRow.iface }
                        }
                    }
                }
                Btn {
                    visible: root.portList
                    text: root.showAllPorts ? "Show cabled ports only"
                                            : "Show all " + (root.device ? root.device.interfaces.filter(i => !i.virtual && i.media !== "other").length : 0) + " ports"
                    onClicked: root.showAllPorts = !root.showAllPorts
                }
            }

            // ---------- Ports NetSim keeps but does not simulate (read-only) ----------
            Section {
                id: otherPortsCard
                tab: "Interfaces"
                title: root.kind === "placeholder" ? "Ports" : "Not simulated yet"
                applies: root.kind === "placeholder" || root.otherPorts.length > 0
                count: root.kind === "placeholder" ? root.otherPorts.filter(p => p.peer !== "").length + " cabled" : ""
                Text {
                    visible: root.otherPorts.length === 0
                    text: "No ports."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                }
                Repeater {
                    model: root.otherPorts
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: modelData.name; color: Theme.text; font.family: Theme.mono; font.pixelSize: 12 }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.peer !== "" ? "→ " + modelData.peer : "not cabled"
                            color: Theme.textMuted; font.pixelSize: Theme.smallFont; elide: Text.ElideRight
                        }
                    }
                }
            }

            // ---------- VLAN database ----------
            Section {
                id: vlansCard
                tab: "VLANs"
                title: "VLANs"
                applies: root.device !== null && root.device.hasVlans
                count: applies ? String(root.device.vlans.length) : ""
                Repeater {
                    model: root.device && root.device.hasVlans ? root.device.vlans : []
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: modelData.id; color: Theme.text; font.family: Theme.mono; font.pixelSize: 12; Layout.preferredWidth: 36 }
                        Text { text: modelData.name; color: Theme.text; font.pixelSize: 12; Layout.preferredWidth: 110; elide: Text.ElideRight }
                        Text { Layout.fillWidth: true; text: modelData.ports; color: Theme.textMuted; font.pixelSize: Theme.smallFont; elide: Text.ElideRight }
                        Btn {
                            visible: modelData.id !== 1
                            text: "✕"; implicitHeight: 24; leftPadding: 7; rightPadding: 7; tip: "Delete this VLAN"
                            onClicked: { const e = root.device.removeVlan(modelData.id); if (e !== "") root.failed(e) }
                        }
                    }
                }
                AddRow {
                    placeholder: "Number"
                    extraPlaceholder: "Name (optional)"
                    buttonText: "Add VLAN"
                    add: (id, name) => root.device.createVlan(id, name)
                }
                Text {
                    Layout.fillWidth: true
                    text: "Put a port into a VLAN in the Ports list under Interfaces. A trunk carries all VLANs to another switch or a router."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
            }

            // ---------- VLAN interfaces (the switch's own addresses) ----------
            Section {
                id: vlanInterfacesCard
                tab: "Interfaces"
                title: root.kind === "l3switch" ? "VLAN interfaces (gateways)" : "Management address"
                applies: root.device !== null && root.device.hasVlans
                Text {
                    Layout.fillWidth: true
                    text: root.kind === "l3switch"
                          ? "Give the switch an address in a VLAN; computers in that VLAN use it as their gateway. Needs IP routing on."
                          : "An address in a VLAN lets you ping and manage this switch. It does not route."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.device && root.device.hasVlans ? root.device.interfaces.length : 0
                    ColumnLayout {
                        id: sviRow
                        required property int index
                        readonly property var iface: root.device && root.device.hasVlans && index < root.device.interfaces.length
                                                     ? root.device.interfaces[index] : null
                        visible: iface !== null && iface.vlanInterface
                        Layout.fillWidth: true
                        spacing: 4
                        RowLayout {
                            Switch {
                                implicitHeight: 22; scale: 0.8
                                checked: sviRow.iface ? sviRow.iface.adminUp : false
                                onToggled: root.device.setAdminUp(sviRow.iface.name, checked)
                            }
                            Text { text: sviRow.iface ? sviRow.iface.name : ""; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                            Item { Layout.fillWidth: true }
                            Text {
                                visible: sviRow.iface !== null && sviRow.iface.adminUp && !sviRow.iface.operUp
                                text: "needs an active port in this VLAN"
                                color: Theme.warn; font.pixelSize: 10
                            }
                            StatusPill {
                                adminUp: sviRow.iface ? sviRow.iface.adminUp : false
                                operUp: sviRow.iface ? sviRow.iface.operUp : false
                                connected: true
                            }
                            Btn {
                                text: "✕"; implicitHeight: 24; leftPadding: 7; rightPadding: 7; tip: "Remove this VLAN interface"
                                onClicked: root.device.removeVirtualInterface(sviRow.iface.name)
                            }
                        }
                        Loader {
                            Layout.fillWidth: true
                            active: sviRow.iface !== null && sviRow.iface.vlanInterface
                            visible: active
                            sourceComponent: AddressEditor { iface: sviRow.iface }
                        }
                        HelperField {
                            iface: sviRow.iface
                            visible: root.kind === "l3switch" && sviRow.iface !== null && sviRow.iface.vlanInterface && sviRow.iface.ip !== ""
                        }
                    }
                }
                AddRow {
                    placeholder: "VLAN"
                    buttonText: "Add VLAN interface"
                    add: text => root.device.addVlanInterface(text)
                }
                Text { visible: root.kind === "switch"; text: "Default gateway"; color: Theme.textMuted; font.pixelSize: Theme.smallFont; Layout.topMargin: 4 }
                Field {
                    id: switchGateway
                    visible: root.kind === "switch"
                    Layout.fillWidth: true
                    placeholderText: "Router address, to reach other networks"
                    property string error: ""
                    invalid: error !== ""
                    readonly property string current: root.kind === "switch" ? root.device.gateway : ""
                    onCurrentChanged: if (!activeFocus) text = current
                    Component.onCompleted: text = current
                    onEditingFinished: error = root.kind === "switch" ? root.device.setGateway(text) : ""
                    Keys.onEscapePressed: { error = ""; text = current; root.forceActiveFocus() }
                }
                ErrorText { text: switchGateway.error }
            }

            // ---------- DHCP server ----------
            Section {
                id: dhcpCard
                tab: "Services"
                title: "DHCP server"
                applies: active
                count: active ? root.device.dhcpPools.length + (root.device.dhcpPools.length === 1 ? " pool" : " pools") : ""
                readonly property bool active: root.device !== null && root.device.hasDhcpServer
                Text {
                    Layout.fillWidth: true
                    text: root.kind === "pc"
                          ? "A pool hands out addresses to computers set to Automatic (DHCP). Give this server a static address in the pool's network."
                          : "A pool hands out addresses to computers set to Automatic (DHCP). It serves the network of the interface the request arrives on."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
                }
                Repeater {
                    model: dhcpCard.active ? root.device.dhcpPools : []
                    RowLayout {
                        id: poolRow
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 8
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text {
                                text: poolRow.modelData.name + (poolRow.modelData.network !== "" ? "  ·  " + poolRow.modelData.network : "")
                                color: Theme.text; font.family: Theme.mono; font.pixelSize: 12
                                elide: Text.ElideRight; Layout.fillWidth: true
                            }
                            Text {
                                text: poolRow.modelData.summary
                                color: poolRow.modelData.network !== "" ? Theme.textMuted : Theme.warn
                                font.pixelSize: Theme.smallFont; elide: Text.ElideRight; Layout.fillWidth: true
                            }
                        }
                        Btn {
                            text: "Edit"; implicitHeight: 24; tip: "Load this pool into the form below"
                            onClicked: {
                                poolName.text = poolRow.modelData.name
                                const net = poolRow.modelData.network.split("/")
                                poolNet.text = net[0]
                                poolMask.text = net.length > 1 ? "/" + net[1] : ""
                                poolGateway.text = poolRow.modelData.router
                                poolDns.text = poolRow.modelData.dns
                            }
                        }
                        Btn { text: "✕"; implicitHeight: 24; leftPadding: 7; rightPadding: 7; tip: "Remove this pool"; onClicked: root.device.removeDhcpPool(poolRow.modelData.name) }
                    }
                }
                RowLayout {
                    Layout.topMargin: 4
                    spacing: 6
                    Field { id: poolName; Layout.fillWidth: true; Layout.preferredWidth: 80; monospace: false; placeholderText: "Pool name"; invalid: poolError.text !== "" }
                    Field { id: poolNet; Layout.fillWidth: true; Layout.preferredWidth: 110; placeholderText: "Network"; invalid: poolError.text !== "" }
                    Field { id: poolMask; Layout.fillWidth: true; Layout.preferredWidth: 80; placeholderText: "Mask or /n"; invalid: poolError.text !== "" }
                }
                RowLayout {
                    spacing: 6
                    Field { id: poolGateway; Layout.fillWidth: true; Layout.preferredWidth: 130; placeholderText: "Default gateway"; invalid: poolError.text !== "" }
                    Field { id: poolDns; Layout.fillWidth: true; Layout.preferredWidth: 130; placeholderText: "DNS server (optional)"; invalid: poolError.text !== ""; onAccepted: savePool.clicked() }
                }
                ErrorText { id: poolError }
                Btn {
                    id: savePool
                    primary: true
                    text: dhcpCard.active && root.device.dhcpPools.some(p => p.name.toLowerCase() === poolName.text.trim().toLowerCase())
                          ? "Update pool" : "Add pool"
                    onClicked: {
                        let net = poolNet.text.trim(), mask = poolMask.text.trim()
                        const slash = net.indexOf("/")
                        if (slash > 0) { mask = net.slice(slash); net = net.slice(0, slash) }
                        poolError.text = root.device.setDhcpPool(poolName.text, net, mask, poolGateway.text, poolDns.text)
                        if (poolError.text === "") { poolName.text = ""; poolNet.text = ""; poolMask.text = ""; poolGateway.text = ""; poolDns.text = "" }
                    }
                }

                Text { text: "Addresses never handed out"; color: Theme.textMuted; font.pixelSize: Theme.smallFont; Layout.topMargin: 6 }
                Repeater {
                    model: dhcpCard.active ? root.device.dhcpExcluded : []
                    RowLayout {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Text { Layout.fillWidth: true; text: modelData.text; color: Theme.text; font.family: Theme.mono; font.pixelSize: 12 }
                        Btn { text: "✕"; implicitHeight: 24; leftPadding: 7; rightPadding: 7; tip: "Hand these out again"; onClicked: root.device.removeDhcpExcluded(index) }
                    }
                }
                AddRow {
                    placeholder: "From"
                    extraPlaceholder: "To (optional)"
                    buttonText: "Exclude"
                    add: (low, high) => root.device.addDhcpExcluded(low, high)
                }

                Text { text: "Addresses handed out"; color: Theme.textMuted; font.pixelSize: Theme.smallFont; Layout.topMargin: 6 }
                Text {
                    visible: dhcpCard.active && root.device.dhcpLeases.length === 0
                    text: "None yet."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                }
                TableRow { header: true; cells: ["IP address", "MAC address", "Pool"]; visible: dhcpCard.active && root.device.dhcpLeases.length > 0 }
                Repeater {
                    model: dhcpCard.active ? root.device.dhcpLeases : []
                    TableRow { required property var modelData; cells: [modelData.ip, modelData.mac, modelData.pool] }
                }
            }

            // ---------- Live tables ----------
            Section {
                id: arpCard
                tab: "Tables"
                title: "ARP table"
                applies: root.hasArp
                count: root.device && applies ? String(root.device.arpTable.length) : ""
                TableRow { header: true; cells: ["IP address", "MAC address", "Port"] }
                Text {
                    visible: root.device && root.device.arpTable.length === 0
                    text: "Empty — entries appear once the device talks to a neighbour."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap; Layout.fillWidth: true
                }
                Repeater {
                    model: root.device && root.hasArp ? root.device.arpTable : []
                    TableRow { required property var modelData; cells: [modelData.ip, modelData.mac, modelData.port] }
                }
            }
            Section {
                id: macCard
                tab: "Tables"
                title: "MAC address table"
                applies: root.hasMacTable
                count: root.device && applies ? String(root.device.macTable.length) : ""
                TableRow { header: true; cells: ["MAC address", "Port"] }
                Text {
                    visible: root.device && root.device.macTable.length === 0
                    text: "Empty — the switch learns addresses from passing frames."
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap; Layout.fillWidth: true
                }
                Repeater {
                    model: root.device && root.hasMacTable ? root.device.macTable : []
                    TableRow { required property var modelData; cells: [modelData.mac, modelData.port] }
                }
            }
        }
    }
}
