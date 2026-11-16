import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Side panel for the selected device: form-based config and its command line.
Rectangle {
    id: root
    required property var app
    property var device: null
    property int tab: 0
    property alias configTab: configView // for the developer input scripts
    width: 470
    color: Theme.surface

    function showTerminal() { tab = 1; terminalView.focusInput() }
    onDeviceChanged: {
        if (device && !device.hasTerminal)
            tab = 0 // a hub has no command line
        nameField.error = ""
        if (device)
            nameField.text = device.name
    }

    Rectangle { width: 1; height: parent.height; color: Theme.border }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        RowLayout {
            Layout.margins: 12
            Layout.bottomMargin: 6
            spacing: 10
            DeviceIcon { width: 34; height: 34; kind: root.device ? root.device.icon : "pc" }
            ColumnLayout {
                spacing: 2
                Field {
                    id: nameField
                    Layout.fillWidth: true
                    monospace: false
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    property string error: ""
                    invalid: error !== ""
                    readonly property string current: root.device ? root.device.name : ""
                    onCurrentChanged: if (!activeFocus) text = current
                    onEditingFinished: if (root.device && text !== current) error = root.device.setName(text)
                    Keys.onEscapePressed: { error = ""; text = current; root.forceActiveFocus() }
                }
                Text { visible: nameField.error !== ""; text: nameField.error; color: Theme.bad; font.pixelSize: Theme.smallFont }
                Text { text: root.device ? root.device.model : ""; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
            }
            Btn { text: "✕"; tip: "Close"; onClicked: root.app.clearSelection() }
        }

        RowLayout {
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 8
            spacing: 4
            Btn { text: "Config"; checked: root.tab === 0; onClicked: root.tab = 0 }
            Btn {
                visible: root.device !== null && root.device.hasTerminal
                text: root.device && root.device.kind === "pc" ? "Terminal" : "CLI"
                checked: root.tab === 1
                onClicked: root.showTerminal()
            }
            Item { Layout.fillWidth: true }
            Btn { text: "Delete device"; onClicked: root.app.deleteSelection() }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.tab
            ConfigTab { id: configView; device: root.device; onFailed: message => root.app.toast(message) }
            TerminalView { id: terminalView; terminal: root.device ? root.device.terminal : null }
        }
    }
}
