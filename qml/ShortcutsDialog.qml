import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// "Device shortcuts…": every model by category with its key; set, change or remove a key,
// or restore the defaults. Keys are captured by `capture` (a ShortcutCapture).
Dialog {
    id: root
    required property var capture

    anchors.centerIn: Overlay.overlay
    width: 460
    height: Math.min(640, (parent ? parent.height : 640) - 60)
    modal: true
    padding: 0
    topPadding: 0
    title: "Device shortcuts"

    background: Rectangle {
        radius: Theme.radius + 2
        color: Theme.surface
        border.color: Theme.border
        border.width: 1
    }
    header: Column {
        padding: 16
        bottomPadding: 10
        spacing: 4
        Text {
            text: root.title
            color: Theme.text
            font.pixelSize: Theme.fontSize + 2
            font.weight: Font.DemiBold
        }
        Text {
            width: root.width - 32
            wrapMode: Text.WordWrap
            text: "Press a model's key on the canvas to start placing it. Keys don't work while you type in a field or the terminal."
            color: Theme.textMuted
            font.pixelSize: Theme.smallFont
        }
    }
    footer: Item {
        implicitHeight: 54
        Rectangle { width: parent.width; height: 1; color: Theme.border }
        Btn {
            x: 16; anchors.verticalCenter: parent.verticalCenter
            text: "Restore defaults"
            onClicked: uiSettings.restoreDefaultShortcuts()
        }
        Btn {
            anchors.right: parent.right; anchors.rightMargin: 16; anchors.verticalCenter: parent.verticalCenter
            text: "Close"
            primary: true
            onClicked: root.close()
        }
    }

    contentItem: ListView {
        id: list
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        topMargin: 4
        bottomMargin: 8
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        // Flattened: one row per model, with its category for the section headers.
        model: {
            const rows = []
            for (const c of topology.categories)
                for (const m of c.models)
                    rows.push({ category: c.label, id: m.id, name: m.name, icon: m.icon })
            return rows
        }
        section.property: "category"
        section.delegate: Text {
            required property string section
            x: 16
            topPadding: 12
            bottomPadding: 4
            text: section
            color: Theme.textMuted
            font.pixelSize: Theme.smallFont
            font.weight: Font.DemiBold
        }
        delegate: Rectangle {
            id: row
            required property var modelData
            readonly property string key: { uiSettings.shortcuts; return uiSettings.shortcutFor(modelData.id) }
            x: 8
            width: list.width - 16
            height: 38
            radius: Theme.radius
            color: hover.hovered ? Theme.surfaceAlt : "transparent"
            HoverHandler { id: hover }

            Item {
                id: glyph
                x: 8; width: 24; height: 24
                anchors.verticalCenter: parent.verticalCenter
                layer.enabled: true // keeps the icon inside the list's clip (curve renderer)
                layer.smooth: true
                DeviceIcon { anchors.fill: parent; kind: row.modelData.icon }
            }
            Text {
                x: glyph.x + glyph.width + 10
                width: keyButton.x - x - 8
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideRight
                text: row.modelData.name
                color: Theme.text
                font.pixelSize: Theme.fontSize
            }
            Btn {
                id: keyButton
                anchors.right: clearButton.left
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                width: 76
                implicitHeight: 26
                text: row.key !== "" ? row.key : "Set key"
                tip: row.key !== "" ? "Change the key" : "Assign a key"
                font.pixelSize: row.key !== "" ? Theme.fontSize : Theme.smallFont
                onClicked: root.capture.start(row.modelData.id, row.modelData.name)
            }
            Btn {
                id: clearButton
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                width: 26
                implicitHeight: 26
                leftPadding: 0; rightPadding: 0
                borderless: true
                enabled: row.key !== ""
                opacity: enabled ? 1 : 0
                text: "✕"
                tip: "Remove the key"
                onClicked: uiSettings.clearShortcut(row.modelData.id)
            }
        }
    }
}
