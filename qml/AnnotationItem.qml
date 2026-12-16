import QtQuick

// A coloured box or a text note on the canvas. Lives in the layer behind cables and
// devices. A box is grabbed by its border only, so its interior stays click-through:
// devices inside can still be selected with a rubber band.
Item {
    id: root
    required property var annotation
    required property var app
    required property Item world

    readonly property int annotationId: annotation ? annotation.annotationId : -1
    readonly property bool isBox: annotation && annotation.kind === "box"
    readonly property bool selected: app.selectedAnnotations.includes(annotationId)
    readonly property bool editing: app.editingAnnotationId === annotationId
    readonly property color tint: annotation ? annotation.color : "transparent"
    readonly property int edge: 10

    x: annotation ? annotation.x : 0
    y: annotation ? annotation.y : 0
    width: isBox ? annotation.width : label.implicitWidth
    height: isBox ? annotation.height : label.implicitHeight

    // Moves this annotation, or the whole selection when it is part of one.
    component Grip: MouseArea {
        property point press // world coordinates
        property bool moved: false
        hoverEnabled: true
        preventStealing: true
        // Not Qt.SizeAllCursor: with Qt 6.11 on current macOS, showing it (or Qt.WaitCursor)
        // crashes inside the platform plugin (QImage::toCGImage). The hand cursors are native.
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        onPressed: mouse => {
            root.world.forceActiveFocus()
            press = mapToItem(root.world, mouse.x, mouse.y)
            moved = false
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            const p = mapToItem(root.world, mouse.x, mouse.y)
            if (!moved) {
                if (Math.hypot(p.x - press.x, p.y - press.y) < 4)
                    return
                moved = true
                const set = root.app.dragSet(-1, root.annotationId)
                root.app.beginDrag(set.devices, set.annotations)
            }
            root.app.dragTo(p.x - press.x, p.y - press.y)
        }
        onReleased: mouse => {
            if (moved) {
                moved = false
                root.app.endDrag()
            } else {
                root.app.annotationClicked(root.annotationId, mouse.modifiers & Qt.ShiftModifier)
            }
        }
        onCanceled: {
            if (moved)
                root.app.endDrag()
            moved = false
        }
    }

    // ---------------- box ----------------
    Rectangle {
        visible: root.isBox
        anchors.fill: parent
        radius: 8
        color: Qt.alpha(root.tint, 0.10)
        border.color: root.tint
        border.width: root.selected ? 2.5 : 1.5
    }
    Grip { visible: root.isBox; x: 0; y: -root.edge / 2; width: root.width; height: root.edge }
    Grip { visible: root.isBox; x: 0; y: root.height - root.edge / 2; width: root.width; height: root.edge }
    Grip { visible: root.isBox; x: -root.edge / 2; y: 0; width: root.edge; height: root.height }
    Grip { visible: root.isBox; x: root.width - root.edge / 2; y: 0; width: root.edge; height: root.height }

    // Resize handles on the corners of a selected box.
    component Handle: Rectangle {
        id: handle
        property bool atLeft: false
        property bool atTop: false
        visible: root.isBox && root.selected && root.app.selectionCount === 1
        x: (atLeft ? 0 : root.width) - 6
        y: (atTop ? 0 : root.height) - 6
        width: 12; height: 12; radius: 3
        color: Theme.surface
        border.color: root.tint
        border.width: 2
        MouseArea {
            anchors.fill: parent
            anchors.margins: -4
            preventStealing: true
            cursorShape: handle.atLeft === handle.atTop ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            property point start
            property rect origin
            property var targets: []
            onPressed: mouse => {
                start = mapToItem(root.world, mouse.x, mouse.y)
                origin = Qt.rect(root.annotation.x, root.annotation.y, root.annotation.width, root.annotation.height)
                targets = root.app.snapTargets([], [root.annotationId])
            }
            onPositionChanged: mouse => {
                if (!pressed)
                    return
                const p = mapToItem(root.world, mouse.x, mouse.y)
                const dx = p.x - start.x, dy = p.y - start.y
                const min = 24
                // The opposite corner stays where it is.
                const w = Math.max(min, handle.atLeft ? origin.width - dx : origin.width + dx)
                const h = Math.max(min, handle.atTop ? origin.height - dy : origin.height + dy)
                const r = root.app.snapResize(Qt.rect(handle.atLeft ? origin.x + origin.width - w : origin.x,
                                                      handle.atTop ? origin.y + origin.height - h : origin.y, w, h),
                                              handle.atLeft, !handle.atLeft, handle.atTop, !handle.atTop, targets)
                root.annotation.setGeometry(r.x, r.y, r.width, r.height)
            }
            onReleased: { targets = []; root.app.endDrag() }
            onCanceled: { targets = []; root.app.endDrag() }
        }
    }
    Handle { atLeft: true; atTop: true }
    Handle { atLeft: false; atTop: true }
    Handle { atLeft: true; atTop: false }
    Handle { atLeft: false; atTop: false }

    // ---------------- text ----------------
    Text {
        id: label
        visible: !root.isBox && !root.editing
        text: root.annotation && root.annotation.text !== "" ? root.annotation.text : "Text"
        opacity: root.annotation && root.annotation.text !== "" ? 1 : 0.4
        color: root.tint
        font.pixelSize: root.annotation ? root.annotation.fontSize : 16
        font.weight: Font.Medium
    }
    Rectangle {
        visible: !root.isBox && root.selected && !root.editing
        anchors.fill: parent
        anchors.margins: -4
        radius: 4
        color: "transparent"
        border.color: Theme.accent
        border.width: 1.5
    }
    Grip {
        visible: !root.isBox && !root.editing
        anchors.fill: parent
        anchors.margins: -4
    }
    Loader {
        active: !root.isBox && root.editing
        sourceComponent: TextEdit {
            id: editor
            text: root.annotation.text
            color: root.tint
            font: label.font
            selectionColor: Theme.accent
            selectByMouse: true
            // Keep a caret-sized target even while empty.
            width: Math.max(implicitWidth, 40)
            Component.onCompleted: { forceActiveFocus(); selectAll() }
            // Clicking elsewhere (or Esc) finishes the edit; Enter adds a line.
            onActiveFocusChanged: if (!activeFocus) root.app.finishEditing(root.annotationId, text)
            Keys.onEscapePressed: root.world.forceActiveFocus()
            Rectangle {
                z: -1
                anchors.fill: parent
                anchors.margins: -4
                radius: 4
                color: Qt.alpha(Theme.surface, 0.9)
                border.color: Theme.accent
                border.width: 1.5
            }
        }
    }
}
