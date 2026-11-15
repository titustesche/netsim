import QtQuick
import QtQuick.Shapes

// Vector icon for a device, drawn on a 48x48 grid and scaled to the item size.
// kind: pc | laptop | server | hub | switch | l3switch | router | accesspoint | placeholder
Item {
    id: root
    property string kind: "pc"
    property color color: Theme.deviceColor(kind)
    implicitWidth: 48
    implicitHeight: 48

    readonly property var bodies: ({
        "router": "M 24 5 A 19 19 0 1 1 23.99 5 Z",
        "switch": "M 6 14 H 42 A 3 3 0 0 1 45 17 V 31 A 3 3 0 0 1 42 34 H 6 A 3 3 0 0 1 3 31 V 17 A 3 3 0 0 1 6 14 Z",
        "l3switch": "M 6 14 H 42 A 3 3 0 0 1 45 17 V 31 A 3 3 0 0 1 42 34 H 6 A 3 3 0 0 1 3 31 V 17 A 3 3 0 0 1 6 14 Z",
        "hub": "M 6 16 H 42 A 3 3 0 0 1 45 19 V 29 A 3 3 0 0 1 42 32 H 6 A 3 3 0 0 1 3 29 V 19 A 3 3 0 0 1 6 16 Z",
        "pc": "M 8 8 H 40 A 2 2 0 0 1 42 10 V 30 A 2 2 0 0 1 40 32 H 8 A 2 2 0 0 1 6 30 V 10 A 2 2 0 0 1 8 8 Z",
        "laptop": "M 12 11 H 36 A 2 2 0 0 1 38 13 V 29 H 10 V 13 A 2 2 0 0 1 12 11 Z",
        "accesspoint": "M 9 28 H 39 A 3 3 0 0 1 42 31 V 37 A 3 3 0 0 1 39 40 H 9 A 3 3 0 0 1 6 37 V 31 A 3 3 0 0 1 9 28 Z",
        "server": "M 15 5 H 33 A 2 2 0 0 1 35 7 V 41 A 2 2 0 0 1 33 43 H 15 A 2 2 0 0 1 13 41 V 7 A 2 2 0 0 1 15 5 Z",
        // Any device NetSim keeps but does not simulate: a plain box (drawn dashed)
        "placeholder": "M 10 9 H 38 A 3 3 0 0 1 41 12 V 36 A 3 3 0 0 1 38 39 H 10 A 3 3 0 0 1 7 36 V 12 A 3 3 0 0 1 10 9 Z"
    })
    readonly property var details: ({
        "router": "M 13 24 H 35 M 31 20 L 35 24 L 31 28 M 17 20 L 13 24 L 17 28 M 24 13 V 35 M 20 17 L 24 13 L 28 17 M 20 31 L 24 35 L 28 31",
        "switch": "M 10 21 H 26 M 22 18 L 26 21 L 22 24 M 38 27 H 22 M 26 24 L 22 27 L 26 30",
        // Switch arrows plus a routing ring
        "l3switch": "M 8 21 H 18 M 15 18 L 18 21 L 15 24 M 40 27 H 30 M 33 24 L 30 27 L 33 30 M 24 18.5 A 5.5 5.5 0 1 1 23.99 18.5 Z",
        // One arrow in, fanning out to all ports
        "hub": "M 9 24 H 20 M 20 24 L 37 20 M 20 24 H 38 M 20 24 L 37 28 M 34 18.5 L 37 20 L 34.5 22.5 M 35 22 L 38 24 L 35 26 M 34.5 25.5 L 37 28 L 34 29.5",
        "pc": "M 24 32 V 38 M 15 40 H 33",
        "laptop": "M 5 34 H 43 L 40 38 H 8 Z",
        // Antenna with radio waves
        "accesspoint": "M 24 28 V 17 M 17 13 A 9 9 0 0 1 31 13 M 12 8.5 A 16 16 0 0 1 36 8.5 M 12 34 L 12.01 34 M 18 34 L 18.01 34",
        "server": "M 18 12 H 30 M 18 18 H 30 M 18 24 H 30 M 24 35 L 24.01 35",
        // A question mark
        "placeholder": "M 19.5 19.5 A 4.5 4.5 0 1 1 26.5 23.2 C 25 24.2 24 25.2 24 27.5 V 28.5 M 24 33 L 24.01 33"
    })

    Shape {
        anchors.centerIn: parent
        width: 48
        height: 48
        scale: Math.min(root.width, root.height) / 48
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            fillColor: Qt.alpha(root.color, 0.16)
            strokeColor: root.color
            strokeWidth: 2
            joinStyle: ShapePath.RoundJoin
            strokeStyle: root.kind === "placeholder" ? ShapePath.DashLine : ShapePath.SolidLine
            dashPattern: [3, 2]
            PathSvg { path: root.bodies[root.kind] || root.bodies["pc"] }
        }
        ShapePath {
            fillColor: "transparent"
            strokeColor: root.color
            strokeWidth: 2
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.details[root.kind] || root.details["pc"] }
        }
    }
}
