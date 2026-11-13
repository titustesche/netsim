import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Simulation mode: transport controls, the list of packet events and a header inspector.
Rectangle {
    id: root
    required property var app
    height: 250
    color: Theme.surface
    readonly property var selected: simulation.selectedEvent

    Rectangle { width: parent.width; height: 1; color: Theme.border }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: 1
        spacing: 0

        // Controls
        ColumnLayout {
            Layout.preferredWidth: 210
            Layout.maximumWidth: 210
            Layout.margins: 12
            Layout.alignment: Qt.AlignTop
            spacing: 8
            Text { text: "SIMULATION"; color: Theme.textMuted; font.pixelSize: Theme.smallFont; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
            Text { text: simulation.timeText; color: Theme.text; font.family: Theme.mono; font.pixelSize: 20 }
            RowLayout {
                spacing: 6
                Btn {
                    text: simulation.playing ? "⏸ Pause" : "▶ Play"
                    primary: !simulation.playing
                    tip: "Step automatically"
                    onClicked: simulation.playing ? simulation.pause() : simulation.play()
                }
                Btn { text: "⏭ Step"; tip: "Advance to the next packet event"; enabled: !simulation.playing; onClicked: simulation.step() }
            }
            RowLayout {
                spacing: 6
                Text { text: "Speed"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Slider {
                    Layout.fillWidth: true
                    from: 0.25; to: 4; stepSize: 0.25
                    value: simulation.speed
                    onMoved: simulation.speed = value
                }
                Text { text: simulation.speed + "×"; color: Theme.text; font.pixelSize: Theme.smallFont; Layout.preferredWidth: 30 }
            }
            Btn { text: "Clear events"; onClicked: simulation.reset() }
            Text {
                Layout.fillWidth: true
                text: simulation.hasPending ? "Packets are waiting — press Step." : "Idle. Run ping or tracert in a device terminal."
                color: Theme.textMuted; font.pixelSize: Theme.smallFont; wrapMode: Text.WordWrap
            }
        }
        Rectangle { Layout.fillHeight: true; width: 1; color: Theme.border }

        // Event list
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 500
            spacing: 0
            RowLayout {
                Layout.margins: 8
                Layout.leftMargin: 12
                spacing: 8
                Text { text: "Time"; Layout.preferredWidth: 70; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Text { text: "Device"; Layout.preferredWidth: 90; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Text { text: "Action"; Layout.preferredWidth: 78; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Text { text: "Packet"; Layout.fillWidth: true; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
                Text { text: simulation.eventCount + " events"; color: Theme.textMuted; font.pixelSize: Theme.smallFont }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: simulation.events
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { }
                property bool follow: true
                onMovementEnded: follow = atYEnd
                onCountChanged: if (follow) Qt.callLater(positionViewAtEnd)

                delegate: Rectangle {
                    id: row
                    required property int traceId
                    required property string time
                    required property string device
                    required property int deviceId
                    required property string action
                    required property string kind
                    required property string summary
                    required property string reason
                    width: list.width
                    height: 24
                    color: root.selected.traceId === traceId ? Qt.alpha(Theme.accent, 0.2) : rowArea.containsMouse ? Theme.surfaceAlt : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 8
                        Text { text: row.time; Layout.preferredWidth: 70; color: Theme.textMuted; font.family: Theme.mono; font.pixelSize: 11 }
                        Text { text: row.device; Layout.preferredWidth: 90; color: Theme.text; font.pixelSize: 12; elide: Text.ElideRight }
                        Text {
                            text: row.action; Layout.preferredWidth: 78; font.pixelSize: 12
                            color: row.action === "Dropped" ? Theme.bad : Theme.text
                        }
                        Rectangle { width: 9; height: 9; radius: 2; color: Theme.kindColor(row.kind) }
                        Text {
                            Layout.fillWidth: true
                            text: row.summary + (row.reason !== "" ? "  —  " + row.reason : "")
                            color: Theme.text; font.pixelSize: 12; elide: Text.ElideRight
                        }
                    }
                    MouseArea {
                        id: rowArea
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: { simulation.select(row.traceId); root.app.pulseDevice(row.deviceId) }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: list.count === 0
                    text: "No packet events yet"
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSize
                }
            }
        }
        Rectangle { Layout.fillHeight: true; width: 1; color: Theme.border }

        // Header inspector
        Flickable {
            Layout.preferredWidth: 340
            Layout.maximumWidth: 340
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: details.implicitHeight + 20
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { }

            ColumnLayout {
                id: details
                x: 12; y: 10
                width: parent.width - 24
                spacing: 6
                Text {
                    visible: root.selected.traceId === undefined
                    Layout.fillWidth: true
                    text: "Select an event to inspect the packet's headers at that hop."
                    color: Theme.textMuted; font.pixelSize: Theme.fontSize; wrapMode: Text.WordWrap
                }
                Text {
                    visible: root.selected.traceId !== undefined
                    Layout.fillWidth: true
                    text: (root.selected.action || "") + " at " + (root.selected.device || "")
                          + (root.selected.interfaceName ? " · " + root.selected.interfaceName : "")
                    color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; wrapMode: Text.WordWrap
                }
                Text {
                    visible: (root.selected.reason || "") !== ""
                    Layout.fillWidth: true
                    text: "Dropped: " + (root.selected.reason || "")
                    color: Theme.bad; font.pixelSize: 12; wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.selected.layers || []
                    ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            Layout.topMargin: 6
                            text: modelData.title
                            color: Theme.accent; font.pixelSize: Theme.smallFont; font.weight: Font.DemiBold
                        }
                        Repeater {
                            model: modelData.fields
                            RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Text { text: modelData.name; Layout.preferredWidth: 130; color: Theme.textMuted; font.pixelSize: 11 }
                                Text { text: modelData.value; Layout.fillWidth: true; color: Theme.text; font.family: Theme.mono; font.pixelSize: 11; wrapMode: Text.WrapAnywhere }
                            }
                        }
                    }
                }
            }
        }
    }
}
