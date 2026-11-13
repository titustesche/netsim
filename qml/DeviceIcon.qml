import QtQuick
import QtQuick.Shapes

// Vector icon for a device kind, drawn on a 48x48 grid and scaled to the item size.
Item {
    id: root
    property string kind: "pc"
    property color color: Theme.deviceColor(kind)
    implicitWidth: 48
    implicitHeight: 48

    Shape {
        anchors.centerIn: parent
        width: 48
        height: 48
        scale: Math.min(root.width, root.height) / 48
        preferredRendererType: Shape.CurveRenderer

        // Body
        ShapePath {
            fillColor: Qt.alpha(root.color, 0.16)
            strokeColor: root.color
            strokeWidth: 2
            joinStyle: ShapePath.RoundJoin
            PathSvg {
                path: root.kind === "router" ? "M 24 5 A 19 19 0 1 1 23.99 5 Z"
                    : root.kind === "switch" ? "M 6 14 H 42 A 3 3 0 0 1 45 17 V 31 A 3 3 0 0 1 42 34 H 6 A 3 3 0 0 1 3 31 V 17 A 3 3 0 0 1 6 14 Z"
                    : "M 8 8 H 40 A 2 2 0 0 1 42 10 V 30 A 2 2 0 0 1 40 32 H 8 A 2 2 0 0 1 6 30 V 10 A 2 2 0 0 1 8 8 Z"
            }
        }
        // Detail
        ShapePath {
            fillColor: "transparent"
            strokeColor: root.color
            strokeWidth: 2
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg {
                path: root.kind === "router"
                      ? "M 13 24 H 35 M 31 20 L 35 24 L 31 28 M 17 20 L 13 24 L 17 28 M 24 13 V 35 M 20 17 L 24 13 L 28 17 M 20 31 L 24 35 L 28 31"
                    : root.kind === "switch"
                      ? "M 10 21 H 26 M 22 18 L 26 21 L 22 24 M 38 27 H 22 M 26 24 L 22 27 L 26 30"
                      : "M 24 32 V 38 M 15 40 H 33"
            }
        }
    }
}
