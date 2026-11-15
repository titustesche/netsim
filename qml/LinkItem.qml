import QtQuick
import QtQuick.Shapes

// A cable between two devices, with a link light and an interface label at each end.
Item {
    id: root
    required property var link   // map from topology.links
    required property var app
    readonly property var devA: topology.device(link.a)
    readonly property var devB: topology.device(link.b)
    readonly property real ax: devA ? devA.x : 0
    readonly property real ay: devA ? devA.y : 0
    readonly property real bx: devB ? devB.x : 0
    readonly property real by: devB ? devB.y : 0
    readonly property real len: Math.max(1, Math.hypot(bx - ax, by - ay))
    readonly property real ux: (bx - ax) / len
    readonly property real uy: (by - ay) / len
    readonly property bool wireless: link.wireless === true
    // Kept from a Packet Tracer file, not simulated: dashed grey, no link lights.
    readonly property bool placeholder: link.placeholder === true
    readonly property bool selected: !wireless && app.selectedLinkId === link.linkId
    // Distance of lights/labels from the device centre, shortened for very short cables.
    readonly property real lightAt: Math.min(46, len * 0.3)

    // The cable. Crossover is dashed; fibre and serial have their own colours; a placeholder
    // cable is a fine grey dash.
    readonly property color cableColor: wireless ? Theme.accent : selected ? Theme.accent
                                       : link.cable === "fiber" || link.cable === "serial" ? Theme.cableColor(link.cable)
                                       : placeholder && !hit.containsMouse ? Qt.alpha(Theme.textMuted, 0.7)
                                       : hit.containsMouse ? Theme.text : Theme.textMuted
    Shape {
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: root.cableColor
            strokeWidth: root.wireless ? 1.5 : (root.selected ? 3.5 : 2) + (root.link.cable === "serial" ? 1 : 0)
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            strokeStyle: root.link.cable === "cross" || root.wireless || root.placeholder ? ShapePath.DashLine : ShapePath.SolidLine
            dashPattern: root.wireless ? [1, 3] : root.placeholder ? [2, 3] : [5, 4]
            startX: root.ax; startY: root.ay
            PathLine { x: root.bx; y: root.by }
        }
    }
    // Hit area along the cable
    Item {
        x: root.ax
        y: root.ay - height / 2
        width: root.len
        height: 16
        transformOrigin: Item.Left
        rotation: Math.atan2(root.by - root.ay, root.bx - root.ax) * 180 / Math.PI
        MouseArea {
            id: hit
            anchors.centerIn: parent
            width: Math.max(0, parent.width - 80)
            height: 16
            enabled: !root.wireless // an association is not a cable: nothing to select or edit
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: { root.forceActiveFocus(); root.app.linkClicked(root.link.linkId) }
        }
    }

    component EndMarker: Item {
        id: end
        property real px
        property real py
        property bool up
        property string label
        property string address
        Rectangle {
            x: end.px - 5; y: end.py - 5
            width: 10; height: 10; radius: 5
            color: end.up ? Theme.ok : Theme.bad
            border.width: 1.5
            border.color: Theme.canvas
        }
    }
    component EndLabel: Rectangle {
        id: tag
        property string label
        property string address
        property int direction: 1 // +1: label of end A, -1: label of end B
        readonly property real half: width / 2 * Math.abs(root.ux) + height / 2 * Math.abs(root.uy)
        // Normally each label sits just clear of its device. When the cable is too short
        // for both, they are stacked around the midpoint, each nudged towards its own end.
        readonly property bool fits: root.len >= 2 * (56 + half) + 8
        readonly property real endX: direction > 0 ? root.ax : root.bx
        readonly property real endY: direction > 0 ? root.ay : root.by
        readonly property real otherY: direction > 0 ? root.by : root.ay
        readonly property real px: fits ? endX + direction * root.ux * (56 + half)
                                        : (root.ax + root.bx) / 2 - direction * root.ux * 24
        readonly property real py: fits ? endY + direction * root.uy * (56 + half)
                                        : (root.ay + root.by) / 2 - direction * root.uy * 24
                                          + (endY < otherY || (endY === otherY && direction > 0) ? -11 : 11)
        x: px - width / 2
        y: py - height / 2
        width: tagText.implicitWidth + 10
        height: tagText.implicitHeight + 4
        radius: 4
        color: Qt.alpha(Theme.surface, 0.92)
        border.width: 1
        border.color: Theme.border
        // A wireless association only shows the computer's address, not port names.
        visible: (root.len > 120 || root.selected || hit.containsMouse) && (!root.wireless || address !== "")
        Text {
            id: tagText
            anchors.centerIn: parent
            textFormat: Text.StyledText
            text: root.wireless ? tag.address
                  : tag.address !== ""
                  ? "<font color='" + Theme.textMuted + "'>" + tag.label + "</font> " + tag.address
                  : "<font color='" + Theme.textMuted + "'>" + tag.label + "</font>"
            color: Theme.text
            font.pixelSize: 10
            font.family: Theme.mono
        }
    }

    EndMarker { visible: !root.wireless && !root.placeholder; px: root.ax + root.ux * root.lightAt; py: root.ay + root.uy * root.lightAt; up: root.link.aUp }
    EndMarker { visible: !root.wireless && !root.placeholder; px: root.bx - root.ux * root.lightAt; py: root.by - root.uy * root.lightAt; up: root.link.bUp }
    // A switchport shows its VLAN role where an address would be: "trunk" or "VLAN 10".
    EndLabel { direction: 1; label: root.link.aIf; address: root.link.aLabel !== "" ? root.link.aLabel : (root.link.aVlan || "") }
    EndLabel { direction: -1; label: root.link.bIf; address: root.link.bLabel !== "" ? root.link.bLabel : (root.link.bVlan || "") }
}
