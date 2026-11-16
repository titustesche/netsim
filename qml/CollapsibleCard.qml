import QtQuick
import QtQuick.Layouts

// A card of the configuration panel: a header with the title and a short count, and the
// card's content below it. Clicking the header collapses or expands the content. The state is
// remembered per device kind (not per device) in the per-user settings (`uiSettings`).
Rectangle {
    id: card
    property string title: ""
    property string count: "" // shown in brackets after the title, e.g. "3" or "1 pool"
    property string cardId: title
    property string kind: ""
    default property alias content: body.data

    // configStateChanged() re-reads the remembered state (cardCollapsed is a plain call).
    property int stateRevision: 0
    readonly property bool collapsed: stateRevision >= 0 && kind !== "" && cardId !== ""
                                      && uiSettings.cardCollapsed(kind, cardId)
    function toggle() {
        if (kind !== "" && cardId !== "")
            uiSettings.setCardCollapsed(kind, cardId, !collapsed)
    }
    Connections {
        target: uiSettings
        function onConfigStateChanged() { card.stateRevision++ }
    }

    Layout.fillWidth: true
    implicitHeight: header.height + (collapsed ? 0 : body.implicitHeight + 10)
    radius: Theme.radius
    color: Theme.surfaceAlt
    border.width: 1
    border.color: Theme.border

    Item {
        id: header
        width: parent.width
        height: 34
        Rectangle {
            anchors.fill: parent
            anchors.margins: 1
            radius: Theme.radius
            color: headerMouse.containsMouse ? Qt.alpha(Theme.border, 0.5) : "transparent"
        }
        Text {
            id: chevron
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 12
            horizontalAlignment: Text.AlignHCenter
            text: "›"
            rotation: card.collapsed ? 0 : 90
            color: Theme.textMuted
            font.pixelSize: 18
        }
        Text {
            id: titleText
            anchors.left: chevron.right
            anchors.leftMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            text: card.title
            color: Theme.text
            font.pixelSize: Theme.fontSize
            font.weight: Font.DemiBold
        }
        Text {
            anchors.left: titleText.right
            anchors.leftMargin: 6
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            visible: card.count !== ""
            text: "(" + card.count + ")"
            color: Theme.textMuted
            font.pixelSize: Theme.smallFont
            elide: Text.ElideRight
        }
        MouseArea {
            id: headerMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: card.toggle()
        }
    }

    ColumnLayout {
        id: body
        x: 10
        y: header.height
        width: parent.width - 20
        spacing: 6
        visible: !card.collapsed
    }
}
