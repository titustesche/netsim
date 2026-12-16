import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root
    required property var app
    // On macOS, New / Open / Save are in the system menu bar and not repeated here.
    readonly property bool mac: Qt.platform.os === "osx"
    height: 46
    color: Theme.surface

    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: 6

        Btn { visible: !root.mac; text: "New"; tip: "New network (Ctrl+N)"; onClicked: root.app.newFile() }
        Btn { visible: !root.mac; text: "Open"; tip: "Open a network file (Ctrl+O)"; onClicked: root.app.openFile() }
        Btn { visible: !root.mac; text: "Save"; tip: "Save (Ctrl+S)"; onClicked: root.app.saveFile() }

        Rectangle { visible: !root.mac; width: 1; height: 22; color: Theme.border; Layout.leftMargin: 6; Layout.rightMargin: 6 }

        Btn {
            text: "Delete"
            tip: "Delete everything selected (Del)"
            enabled: root.app.selectionCount > 0 || root.app.selectedLinkId >= 0
            onClicked: root.app.deleteSelection()
        }

        Item { Layout.fillWidth: true }

        Btn {
            id: diagButton
            readonly property int count: topology.diagnostics.length
            visible: count > 0
            text: "⚠ " + count + (count === 1 ? " hint" : " hints")
            checked: true
            tint: Theme.warn
            tip: "Likely configuration mistakes"
            onClicked: root.app.showDiagnostics(diagButton)
        }

        // Realtime / Simulation segmented control
        Rectangle {
            Layout.leftMargin: 6
            implicitWidth: modeRow.implicitWidth + 4
            implicitHeight: 34
            radius: Theme.radius + 2
            color: Theme.surfaceAlt
            border.width: 1
            border.color: Theme.border
            Row {
                id: modeRow
                anchors.centerIn: parent
                spacing: 2
                Btn {
                    text: "Realtime"
                    checked: simulation.mode === "realtime"
                    borderless: true
                    tip: "Packets flow at real speed"
                    onClicked: simulation.mode = "realtime"
                }
                Btn {
                    text: "Simulation"
                    checked: simulation.mode === "simulation"
                    borderless: true
                    tip: "Pause time and step through packets one by one"
                    onClicked: simulation.mode = "simulation"
                }
            }
        }

        Btn {
            Layout.leftMargin: 6
            text: "Snap"
            checked: uiSettings.snapEnabled
            tip: "Align to nearby objects while dragging"
            onClicked: uiSettings.snapEnabled = !uiSettings.snapEnabled
        }
    }
}
