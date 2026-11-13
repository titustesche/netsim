import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Form-based configuration of the selected device. Edits apply on Enter or when the
// field loses focus; rejected input shows the reason underneath and is not applied.
Flickable {
    id: root
    property var device: null
    readonly property string kind: device ? device.kind : ""
    property bool showAllPorts: false

    contentWidth: width
    contentHeight: column.implicitHeight + 24
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { }

    Timer {
        interval: 700; repeat: true
        running: root.visible && root.device !== null
        onTriggered: root.device.refreshTables()
    }

    component SectionTitle: Text {
        Layout.topMargin: 10
        color: Theme.textMuted
        font.pixelSize: Theme.smallFont
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
        font.letterSpacing: 0.6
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
            text: parent.operUp ? "up" : !parent.adminUp ? "disabled" : parent.connected ? "down — far end disabled" : "down — no cable"
        }
    }

    // IP address + mask editor for one interface.
    component AddressEditor: ColumnLayout {
        id: editor
        property var iface: null
        property string error: ""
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
            if (!iface || !root.device)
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

    component Card: Rectangle {
        default property alias content: cardColumn.data
        Layout.fillWidth: true
        implicitHeight: cardColumn.implicitHeight + 20
        radius: Theme.radius
        color: Theme.surfaceAlt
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

    ColumnLayout {
        id: column
        x: 14
        y: 10
        width: root.width - 28
        spacing: 8

        // ---------- PC ----------
        SectionTitle { text: "Network settings"; visible: root.kind === "pc" }
        Card {
            visible: root.kind === "pc"
            RowLayout {
                Text { text: "FastEthernet0"; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
                Item { Layout.fillWidth: true }
                StatusPill {
                    readonly property var i: root.kind === "pc" ? root.device.interfaces[0] : null
                    adminUp: i ? i.adminUp : false; operUp: i ? i.operUp : false; connected: i ? i.connected : false
                }
            }
            AddressEditor {
                Layout.fillWidth: true
                iface: root.kind === "pc" ? root.device.interfaces[0] : null
            }
            Text { text: "Default gateway"; color: Theme.textMuted; font.pixelSize: Theme.smallFont; Layout.topMargin: 4 }
            Field {
                id: gatewayField
                Layout.fillWidth: true
                placeholderText: "Router address in this subnet"
                property string error: ""
                invalid: error !== ""
                readonly property string current: root.kind === "pc" ? root.device.gateway : ""
                onCurrentChanged: if (!activeFocus) text = current
                Component.onCompleted: text = current
                onEditingFinished: error = root.kind === "pc" ? root.device.setGateway(text) : ""
                Keys.onEscapePressed: { error = ""; text = current; root.forceActiveFocus() }
            }
            ErrorText { text: gatewayField.error }
            Text {
                text: root.kind === "pc" ? "MAC " + root.device.interfaces[0].mac
                      + (root.device.interfaces[0].peer !== "" ? "  ·  cabled to " + root.device.interfaces[0].peer : "  ·  not cabled") : ""
                color: Theme.textMuted; font.pixelSize: Theme.smallFont
            }
        }

        // ---------- Router interfaces ----------
        SectionTitle { text: "Interfaces"; visible: root.kind === "router" }
        Repeater {
            model: root.kind === "router" ? root.device.interfaces.length : 0
            Card {
                id: ifCard
                required property int index
                readonly property var iface: root.device && root.kind === "router" ? root.device.interfaces[index] : null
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
                    Item { Layout.fillWidth: true }
                    StatusPill {
                        adminUp: ifCard.iface ? ifCard.iface.adminUp : false
                        operUp: ifCard.iface ? ifCard.iface.operUp : false
                        connected: ifCard.iface ? ifCard.iface.connected : false
                    }
                }
                AddressEditor { Layout.fillWidth: true; iface: ifCard.iface }
                Text {
                    visible: ifCard.iface && ifCard.iface.peer !== ""
                    text: ifCard.iface ? "Cabled to " + ifCard.iface.peer : ""
                    color: Theme.textMuted; font.pixelSize: Theme.smallFont
                }
            }
        }

        // ---------- Static routes ----------
        SectionTitle { text: "Static routes"; visible: root.kind === "router" }
        Card {
            visible: root.kind === "router"
            Text {
                visible: root.kind === "router" && root.device.routes.length === 0
                text: "No static routes. Connected networks are routed automatically."
                color: Theme.textMuted; font.pixelSize: Theme.smallFont
                wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            Repeater {
                model: root.kind === "router" ? root.device.routes : []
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

        // ---------- Switch ports ----------
        SectionTitle { text: "Ports"; visible: root.kind === "switch" }
        Card {
            visible: root.kind === "switch"
            Text {
                visible: root.kind === "switch" && !root.showAllPorts && !root.device.interfaces.some(i => i.connected)
                text: "No ports are cabled yet."
                color: Theme.textMuted; font.pixelSize: Theme.smallFont
            }
            Repeater {
                model: root.kind === "switch" ? root.device.interfaces.length : 0
                RowLayout {
                    required property int index
                    readonly property var iface: root.device && root.kind === "switch" ? root.device.interfaces[index] : null
                    visible: iface && (root.showAllPorts || iface.connected)
                    Layout.fillWidth: true
                    Switch {
                        implicitHeight: 20; scale: 0.75
                        checked: parent.iface ? parent.iface.adminUp : false
                        onToggled: root.device.setAdminUp(parent.iface.name, checked)
                    }
                    Text { text: parent.iface ? parent.iface.shortName : ""; color: Theme.text; font.family: Theme.mono; font.pixelSize: 12; Layout.preferredWidth: 52 }
                    Text { Layout.fillWidth: true; text: parent.iface && parent.iface.peer !== "" ? "→ " + parent.iface.peer : ""; color: Theme.textMuted; font.pixelSize: Theme.smallFont; elide: Text.ElideRight }
                    StatusPill {
                        adminUp: parent.iface ? parent.iface.adminUp : false
                        operUp: parent.iface ? parent.iface.operUp : false
                        connected: parent.iface ? parent.iface.connected : false
                    }
                }
            }
            Btn { text: root.showAllPorts ? "Show cabled ports only" : "Show all 26 ports"; onClicked: root.showAllPorts = !root.showAllPorts }
        }

        // ---------- Live tables ----------
        SectionTitle { text: "ARP table"; visible: root.kind === "pc" || root.kind === "router" }
        Card {
            visible: root.kind === "pc" || root.kind === "router"
            TableRow { header: true; cells: ["IP address", "MAC address", "Port"] }
            Text {
                visible: root.device && root.device.arpTable.length === 0
                text: "Empty — entries appear once the device talks to a neighbour."
                color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            Repeater {
                model: root.device && root.kind !== "switch" ? root.device.arpTable : []
                TableRow { required property var modelData; cells: [modelData.ip, modelData.mac, modelData.port] }
            }
        }
        SectionTitle { text: "MAC address table"; visible: root.kind === "switch" }
        Card {
            visible: root.kind === "switch"
            TableRow { header: true; cells: ["MAC address", "Port"] }
            Text {
                visible: root.device && root.device.macTable.length === 0
                text: "Empty — the switch learns addresses from passing frames."
                color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            Repeater {
                model: root.device && root.kind === "switch" ? root.device.macTable : []
                TableRow { required property var modelData; cells: [modelData.mac, modelData.port] }
            }
        }
    }
}
