# Alignment snapping (smart guides) — design

Date: 2026-12-16 · Status: draft for approval

## Intent

The user is building networks by hand on the workspace. Layouts that are properly aligned are quicker to
take in at a glance. NetSim should help by snapping objects to the positions that matter while they are
dragged, the way PowerPoint's smart guides do. This is **not** a fixed grid: nothing snaps to arbitrary
multiples of a step, only to other objects' lines.

The user called this a draft. More snap targets may be added later, so the snap rules must be easy to
extend and pinned down by tests.

## Goals

- **Devices and text, against other devices and text:** while dragging, an object's centre lines and edges
  snap to those of other devices and texts, on X and Y independently. The user's example: a router
  at (20, 566) and another dragged to (23, 400) → the dragged one lands at (20, 400). The same works for Y.
- **Boxes (rectangle annotations), against other boxes:** a box's top, bottom, left and right edges snap
  to other boxes' edges. Its centre lines snap to other boxes' centre lines (PowerPoint does this; my call).
- **Objects inside a box:** a device or text whose centre lies inside a box snaps to:
  - the box's centre lines (horizontal and vertical);
  - its edges, **inset** by 16 px. The object's outline stops 16 px inside the border rather than touching
    it (user picked "inset" over "flush").
- **Resizing a box:** the edge(s) being dragged by a corner handle snap to the same targets as a moving
  box's edges. The opposite corner stays fixed.
- **Drawing a new box** with the box tool is a resize from the press corner, so its moving corner snaps the
  same way (my call: PowerPoint does this, and it is where aligned boxes are made in the first place).
- **Multi-selection:** when several selected things are dragged together, the selection's bounding
  rectangle (edges and centre lines) snaps as a whole. Whatever is moving is never a target; everything
  else is, including selected items that are not being dragged (dragging an unselected item moves only
  that item, as today).
- **Guide lines:** while a snap is active on an axis, a thin accent-coloured line is drawn along the snapped
  line. It spans from the moving object to the farthest object it is aligned with, plus a few pixels
  either side. The guides disappear on release.
- **Toggle:** a "Snap" on/off button in the toolbar at the top (user's choice, instead of holding a key). It
  is on by default and remembered between runs in the app's UI settings. There is no modifier-key override.

## Non-goals

- A fixed grid or grid display.
- Equal-spacing guides ("these three are evenly spaced"). PowerPoint has them; this could be a later
  addition.
- Boxes snapping to devices or text, or devices snapping to a box from outside it.
- Snapping cables, cable bend points, or anything in the physical view.
- Changing the `.pkt` format. Snapping only changes where things end up; the positions are saved as
  before. Packet Tracer has nothing equivalent, so the toggle is an app setting, not stored in the file.

## Anti-goals

- **Sticky objects.** Once snapped, an object must follow the mouse away again as soon as the pointer
  leaves the threshold. It must never stay stuck because snapped offsets accumulated.
- **Zoom-dependent feel.** "Close enough" is measured on screen, so snapping feels the same at 0.4× and 2.5×.
- **Surprise jumps on click.** A click without a drag (under the existing 4 px threshold) moves nothing.

## Constraints and how it works today

- **Devices.** `qml/DeviceItem.qml` positions a zero-size item at `device.x/y`, which is the device's
  **centre** in world coordinates.
  - The visible footprint is the 76×76 halo around the centre, with the name label below it (y 34..~50).
    The click area is 76×84.
  - A drag adds the per-move mouse delta: `setPosition(x + dx, y + dy)`.
- **Annotations.** `qml/AnnotationItem.qml` positions boxes and texts by their **top-left** `x/y`.
  - A box's size comes from the model (`width/height`). A text's size comes from its QML label's
    `implicitWidth/Height`; the model doesn't know it.
  - A move uses `moveBy(dx, dy)` per mouse move. The four corner handles call `setGeometry(x, y, w, h)`
    (minimum size 24) relative to the geometry at press.
- **Multi-selection.** It moves through `moveSelection(dx, dy)` in `qml/Main.qml`, which calls
  `setPosition`/`moveBy` for each selected item.
- **Zoom.** `qml/Workspace.qml` zooms between 0.4 and 2.5 (`zoom`, `toWorld`, `fromWorld`). The world
  layer is scaled by `zoom`.
- **Settings.** UI settings persist through `UiSettings` (`src/app/uisettings.*`, QSettings).
- **Tests.** C++ logic lives in the libraries (`simapp` for app-level logic) and is covered by Qt Test
  suites (`tests/tst_<name>.cpp`, auto-discovered). There are no QML tests.

## Approaches

| | Approach | Trade-off |
|---|---|---|
| **A (picked)** | Snap rules in a pure C++ class in `simapp`; QML gathers rectangles, calls it, applies the result and draws the guides. | Unit-tested like the rest of NetSim; one function serves devices, text, boxes, group moves and resizing; a little QML↔C++ plumbing. |
| B | Snap rules as a JavaScript helper in the QML files. | Quicker to wire, but untested (no QML tests). Breaks quietly as targets are added later. |
| C | Fixed grid. | Ruled out by the user: they want PowerPoint-style alignment, not a grid. |

The user picked **A** because more snap targets will come later and tests keep that safe.

## Design

### The snap engine (C++, `simapp`)

A pure, stateless unit: no QObject state, no knowledge of the topology. Suggested shape (names are the
builder's call):

```cpp
struct SnapRect { QRectF rect; enum Kind { Object, Box } kind; };

struct SnapResult {
    QPointF delta;        // the delta to apply after snapping (move)
    QRectF  rect;         // the resulting rectangle (move or resize)
    QList<QLineF> guides; // world-space guide segments to draw
};

// Moving: `moving` is the rectangle being dragged (one object, or a selection's bounding rect).
// `movingKind` decides which rule set applies. `proposed` is the unsnapped delta from the drag start.
SnapResult snapMove(QRectF moving, SnapRect::Kind movingKind, QPointF proposed,
                    const QList<SnapRect> &targets, qreal threshold);

// Resizing a box: which edges are being dragged (left/right, top/bottom), the unsnapped proposed
// rectangle, and the same targets.
SnapResult snapResize(QRectF proposed, Qt::Edges dragged, const QList<SnapRect> &targets, qreal threshold);
```

**Rules.** X and Y are handled separately. On each axis, the candidate with the smallest distance within
`threshold` wins. Ties go to the first candidate found; the order must be deterministic so tests are stable.

**Snap lines of a moving rectangle on one axis:** its min edge, its centre and its max edge.

**Target lines on one axis, by the moving kind:**

- **Object** (a device, a text, or a selection without boxes):
  - other objects' min edge, centre and max edge, matched **same side only**: left↔left, right↔right,
    top↔top, bottom↔bottom, centre↔centre (my call: objects are aligned, not butted against each other, and
    left↔right pairs would fire every time two halos touch and fight the centre snap);
  - for every box that contains the moving rectangle's **proposed centre**:
    - the box's centre line, matched to the moving centre;
    - the box's min edge + 16, matched to the moving min edge;
    - the box's max edge − 16, matched to the moving max edge.
- **Box** (a box, or a selection containing at least one box; my call: such a selection is a framed
  group, so it lines up with other frames and ignores loose devices and texts):
  - other boxes' min edge, centre and max edge. Devices and texts are not targets.
  - Any moving edge may snap to any target edge: left↔left, left↔right, right↔left, right↔right. This
    lets boxes sit flush side by side as well as aligned. Centre snaps only to centre.

**Matching edges to centres:** edge↔centre matching is out for the draft. Only edge↔edge and centre↔centre.

**Resize:** only the dragged edges snap. Each one snaps to the Box target lines on its axis. The result
must still respect the 24 px minimum size; if a snap would break it, that axis doesn't snap.

**Guides:** for each snapped axis, one segment along the snapped coordinate (my calls):
- For a snap to another object's or box's line: the segment spans the union, on the other axis, of the
  moving rectangle and every target whose line **of the matched kind** lies on that coordinate (within
  0.5 world px). Matched kind means: for a centre snap, targets whose centre is there; for an edge snap,
  targets with any edge there. Extended by 8 px at both ends.
- For a snap to a box's centre line or inset line: the segment spans that box's full extent on the other
  axis (so the line is seen across the whole box), without the 8 px extension.
- The engine therefore keeps, per winning candidate, the snapped coordinate, its kind and the target(s)
  it came from.

**Threshold:** the caller passes `8 / zoom` (8 screen pixels in world units).

**Exposure to QML:** a small QObject wrapper with `Q_INVOKABLE` functions taking and returning plain
QVariant maps or lists, registered like the other app objects. The pure functions underneath are what the
tests call.

### Rectangles used for snapping

- **Device:** the 76×76 halo square around its centre (`x−38, y−38, 76, 76`). Its centre is the device
  position, which is what users read as "where the router is". The label isn't included: labels vary in
  width and would make aligned devices with different names drift.
- **Text:** its item rectangle (`x, y, implicitWidth, implicitHeight`).
- **Box:** its model rectangle.
- **Selection:** the bounding rectangle of the selected items' rectangles above.
  - The selection uses the **Box** rules if it contains any box.
  - Otherwise it uses the **Object** rules, including inset/centre snapping inside the box that holds the
    selection's centre.

### Drag mechanics change

Today each drag step adds the per-move delta to the current position. With snapping, that accumulates the
snap offsets and objects get stuck. Instead:

- **On press:** remember the start geometry of everything that will move, and collect the target
  rectangles. Targets are every device, text and box that isn't moving; they don't move during the drag.
- **On each move:** proposed delta = mouse position − press position (world coordinates).
  - If snapping is on, call `snapMove` with the moving rectangle, the proposed delta and the targets.
  - Set every moving item to start position + the (snapped) delta. This is absolute positioning:
    `setPosition` for devices, and `setGeometry` or a new absolute setter for annotations.
- **On release:** clear the guides.

`moveSelection(dx, dy)` becomes a start/move/end trio, or takes an absolute delta from the start; the
builder picks. Its only callers today are the drag handlers in `DeviceItem.qml` and `AnnotationItem.qml`.

Resize handles already work from the geometry at press. They pass the proposed rectangle through
`snapResize` before `setGeometry`. The box tool's rubber band in `Workspace.qml` does the same for its
moving corner before the box is created; it shows the guides while drawing.

### Guide layer

The guides are drawn in a layer of `Workspace.qml` inside the zoomed world, above annotations, cables and
devices. Each line is 1 screen pixel wide (`1 / zoom` in world units) in the theme's accent colour. The
drag code sets the current guides on the workspace, for example a `guides` list property, and clears them
on release.

### Toggle

- A checkable "Snap" button in `qml/Toolbar.qml`, next to the Realtime/Simulation control, with the
  tooltip "Align to nearby objects while dragging".
- The state lives in `UiSettings` (`snapEnabled`, default true, persisted). With snapping off, drags behave
  exactly as today, but through the new absolute-from-start path.

## Testing

- **New suite `tests/tst_snapping.cpp`** for the pure functions. At least:
  - device ↔ device centre snap on X and on Y, including the user's example: target at (20, 566), drag to
    (23, 400) → (20, 400);
  - no snap just outside the threshold;
  - threshold scaling: the same screen distance at zoom 0.5 and 2;
  - the nearest candidate wins, with ties deterministic;
  - text ↔ device edge snap;
  - object inside a box: centre lines, the 16 px inset on all four sides, and no inset snap when the
    object's centre is outside the box;
  - box ↔ box: all four edge pairings and centre;
  - object ↔ object: same-side edges snap, opposite sides (left↔right) do not;
  - a selection with a box ignores devices and texts as targets;
  - resize: only the dragged edges snap, and the minimum size is respected;
  - a selection bounding rect: object rules versus box rules;
  - guide segment extents: object line, matched kind only, and full box extent for centre/inset snaps.
- **Persistence:** `UiSettings` for `snapEnabled`, in its existing suite.
- **Manual check in the app:** drag, multi-drag, resize, drawing a new box, toggle, and the zoom extremes.

## Left to the builder

- Exact names, the QML↔C++ data format, and how the wrapper is registered.
- Whether `moveSelection` becomes start/move/end or takes an absolute delta.
- How the guide layer gets its data (property on the workspace or the app).
- The toggle's exact look, within the existing `Btn` style.

## Feedback round 1 (user, 2026-12-16, after trying it)

These override the rules above where they conflict.

1. **Guide lines end at the objects' centres and sit behind them.**
   - An alignment guide runs, along its line, from the moving object's centre to the farthest matched
     target's centre, measured on the other axis. There is no overhang.
   - The guide layer is drawn behind cables and devices, directly above the annotation layer, so lines
     still show over a box's fill.
   - Guides for a box's centre or inset line keep spanning that box (my call).
2. **Equal spacing snaps (PowerPoint-style).** On each axis, a candidate puts the moving rectangle at the
   same gap as its neighbours:
   - **between A and B:** gap(A, moving) == gap(moving, B);
   - **beyond a pair:** gap(B, moving) == gap(A, B), on either side.

   Rules for which targets count:
   - Only targets whose range on the other axis overlaps the moving rectangle's count, i.e. objects in
     the same row or column.
   - Only targets of the same rule set count: objects with objects, boxes with boxes.
   - A, B are the nearest such neighbours.

   Spacing candidates compete with alignment candidates by distance. The guide is a "spacing" guide: a
   segment across each equal gap, with small end ticks, drawn at the middle of the overlap on the other
   axis.
3. **Edges snap to opposite edges for objects too**, as in PowerPoint: a top edge snaps to another object's
   bottom edge, a left edge to a right edge. This replaces the "same side only" call for objects. Box
   rules are unchanged.
4. **Show every guide that matches.** On an axis, every candidate whose offset equals the winning offset
   (within 0.5 world px) gets its guide. For example, same-size PCs aligned on Y show top, centre and
   bottom lines at once, instead of one line jumping between them.
