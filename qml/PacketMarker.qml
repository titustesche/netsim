import QtQuick

// A packet travelling along a cable. Destroys itself on arrival.
Rectangle {
    id: root
    property real fromX
    property real fromY
    property real toX
    property real toY
    property string kind: "icmp"
    property int duration: 350
    property real t: 0

    x: fromX + (toX - fromX) * t - width / 2
    y: fromY + (toY - fromY) * t - height / 2
    z: 5
    width: 16
    height: 11
    radius: 2
    color: Theme.kindColor(kind)
    border.width: 1
    border.color: Qt.darker(color, 1.5)
    antialiasing: true

    // Envelope flap
    Rectangle { x: 2; y: 3; width: 6.5; height: 1; rotation: 30; color: Qt.darker(root.color, 1.7); antialiasing: true }
    Rectangle { x: 7.5; y: 3; width: 6.5; height: 1; rotation: -30; color: Qt.darker(root.color, 1.7); antialiasing: true }

    NumberAnimation on t {
        from: 0; to: 1
        duration: root.duration
        easing.type: Easing.InOutQuad
        onFinished: root.destroy()
    }
}
