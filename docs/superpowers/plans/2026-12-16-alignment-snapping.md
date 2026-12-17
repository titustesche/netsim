# Alignment Snapping Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** PowerPoint-style smart guides. Devices, texts and boxes snap to other objects' lines while they are
dragged or resized, guide lines are drawn, and a toolbar toggle turns it on or off.

**Architecture:**
- A pure C++ snap engine in `simapp` (`snap::snapMove`, `snap::snapResize`), unit-tested.
- A thin QObject wrapper (`SnapHelper`) exposed to QML as the context property `snapper`.
- QML drags switch to "start geometry + total offset" and ask `snapper` for the snapped offset. A guide
  layer in the workspace draws the returned segments.

**Tech Stack:** Qt 6.11, C++17, QML, Qt Test, CMake + Ninja (`./bt.sh` builds `build/dev` and runs ctest).

**Spec:** `docs/superpowers/specs/2026-12-16-alignment-snapping-design.md`

## Global Constraints

- Threshold: 8 screen px, passed in as `8 / zoom` world units.
- Inset inside a box: 16 world px. Guide overhang: 8 world px. Minimum box size: 24.
- Objects match edges on the same side only. Boxes match any edge to any edge. Centre matches only centre.
  There is no edge↔centre matching.
- Device snap rectangle: `(x-38, y-38, 76, 76)`, because the device x/y is its centre. Text: item
  `x, y, implicitWidth, implicitHeight`. Box: model rectangle.
- Toggle: `UiSettings.snapEnabled`, default `true`, persisted under the QSettings key `snapEnabled`. Toolbar
  button text "Snap", tooltip "Align to nearby objects while dragging". No modifier key.
- Nothing is added to `.pkt` files.
- Commits use conventional style and end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
  No personal paths or names.

## Review Focus

1. **Dragging away after a snap** must let go as soon as the pointer is past the threshold. Covered by
   `tst_snapping::releasesBeyondThreshold`.
2. **An empty text** (width 0) or an empty canvas (no targets) returns the proposed delta unchanged.
   Covered by `noTargetsKeepsProposal` and `zeroSizeRectIsSafe`.
3. **An object inside a small box** where both insets and the centre are within the threshold: the nearest
   wins, and the outcome is deterministic. Covered by `insideSmallBoxNearestWins`.
4. **Nested boxes:** an object inside two boxes snaps to both boxes' lines, and the nearest wins. Covered by
   `nestedBoxesBothCount`.
5. **Resize that would shrink below 24:** that axis isn't snapped. Covered by `resizeKeepsMinimumSize`.

---

### Task 1: Snap engine

**Files:**
- Create: `src/app/snapping.h`, `src/app/snapping.cpp`
- Modify: `CMakeLists.txt` (add both to `simapp`)
- Test: `tests/tst_snapping.cpp`. It is auto-discovered and links `simapp`; check that
  `tests/CMakeLists.txt` maps the name to `simapp`, and add it if not.

**Interfaces — Produces:**

```cpp
namespace snap {
enum class Kind { Object, Box };
struct Target { QRectF rect; Kind kind; };
struct Result {
    QPointF delta;        // snapMove: snapped delta; snapResize: unused (0,0)
    QRectF rect;          // the resulting rectangle
    QList<QLineF> guides; // world-space segments, at most one per axis
};
constexpr qreal kInset = 16, kGuideOverhang = 8, kMinBoxSize = 24;
Result snapMove(const QRectF &moving, Kind kind, QPointF proposed,
                const QList<Target> &targets, qreal threshold);
Result snapResize(const QRectF &proposed, Qt::Edges dragged,
                  const QList<Target> &targets, qreal threshold);
}
```

**Candidates per axis**, from the spec's "Design" section:
- **Object moving:**
  - object targets: min↔min, centre↔centre, max↔max;
  - for each box target containing the moved rectangle's centre: centre↔box centre,
    min↔box min + 16, max↔box max − 16.
- **Box moving:** box targets only. Any edge to any edge (min/max × min/max); centre↔centre.
- **Choosing:** the smallest |distance| ≤ threshold wins. Ties go to the first candidate in target order,
  then in the order min, centre, max.

**Guides:**
- For an object or box line: the union, on the other axis, of the moved rectangle and every target whose
  line of the matched kind lies within 0.5 of the snapped coordinate, plus the overhang at both ends.
- For a box centre or inset line: that box's extent on the other axis, with no overhang.

- [ ] **Step 1: Write the failing tests** in `tests/tst_snapping.cpp`. Device rectangles use the 76×76
  square centred on the position. Threshold 8 unless stated.
  - `userExampleSnapsX`: target device centred at (20, 566); moving device starts centred at (0, 0), proposed
    delta (23, 400) → `delta == (20, 400)`. One guide with x == 20, spanning y from 400−38−8 to 566+38+8.
  - `releasesBeyondThreshold`: same, proposed (29, 400) → `delta == (29, 400)`. No guides.
  - `thresholdIsCallersUnit`: proposed (23, 400) with threshold 2 → no snap.
  - `textSameSideEdgeOnly`: text target at (100, 0, 60, 20). A moving object whose left edge lands at 103
    snaps to left = 100. A moving object whose left edge lands at 163, near the target's right edge 160,
    does **not** snap on X.
  - `insideBoxCentreAndInsets`: box target (0, 0, 400, 300). A device whose centre lands at (198, 150)
    snaps its centre to x 200. One whose left edge lands at 19 snaps to 16. One whose right edge lands at
    386 snaps to 384. The guide for the box centre spans y 0..300.
  - `outsideBoxNoInset`: the device centre is outside the box, so there is no inset or centre snap.
  - `boxEdgesAnyPairing`: box target (0, 0, 100, 100). A moving box whose left lands at 103 snaps to 100
    (left↔right). One whose top lands at −4 snaps to 0. Device targets are ignored when a box is moving.
  - `boxCentreToCentre`.
  - `insideSmallBoxNearestWins`, `nestedBoxesBothCount`, `noTargetsKeepsProposal`, `zeroSizeRectIsSafe`
    (see Review Focus).
  - `resizeOnlyDraggedEdges`: target box (300, 0, 50, 50). Resizing proposed (200, 0, 97, 50) with
    `Qt::RightEdge`: the right edge at 297 snaps to the target's left edge 300 → `rect == (200, 0, 100, 50)`.
    With a target whose left edge is at 203 and only `Qt::RightEdge` dragged, the left edge never moves.
  - `resizeKeepsMinimumSize`: a snap that would make the width 20 doesn't happen.
  - `guideMatchedKindOnly`: a centre snap to x = 20. A text whose left edge is at 20 doesn't extend the
    guide.
- [ ] **Step 2:** Run `./bt.sh -R snapping`. Expected: build fails, because `snapping.h` is missing.
- [ ] **Step 3:** Implement `snapping.h/.cpp` with the interface above. Write one helper per axis that takes
  the moving min/centre/max and the candidate list, and returns the winning offset plus the matched kind
  and source. `snapMove` and `snapResize` both use it.
- [ ] **Step 4:** Run `./bt.sh -R snapping`. Expected: PASS.
- [ ] **Step 5:** Commit: `feat(app): snap engine for alignment guides`.

### Task 2: QML bridge and the toggle setting

**Files:**
- Create: `src/app/snaphelper.h`, `src/app/snaphelper.cpp` (add to `simapp`)
- Modify:
  - `src/app/uisettings.h/.cpp`
  - `src/app/main.cpp` (context property `snapper`, next to `uiSettings` at about line 66)
  - `qml/Toolbar.qml`
- Test: `tests/tst_snapping.cpp` (wrapper), `tests/tst_uisettings.cpp` (setting)

**Interfaces — Consumes:** Task 1. **Produces:**

```cpp
class SnapHelper : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // targets: list of {x, y, width, height, box: bool}.
    // Returns {dx, dy, guides: [{x1, y1, x2, y2}, ...]}.
    Q_INVOKABLE QVariantMap move(QRectF moving, bool movingIsBox, QPointF proposed,
                                 const QVariantList &targets, qreal threshold) const;
    // Returns {x, y, width, height, guides}.
    Q_INVOKABLE QVariantMap resize(QRectF proposed, bool left, bool right, bool top, bool bottom,
                                   const QVariantList &targets, qreal threshold) const;
};
// UiSettings:
Q_PROPERTY(bool snapEnabled READ snapEnabled WRITE setSnapEnabled NOTIFY snapEnabledChanged)
```

- [ ] **Step 1: Write the failing tests.**
  - `tst_snapping::helperRoundTrip`: `SnapHelper().move(...)` with the user-example input, using a
    QVariantMap target → `dx == 20`, `dy == 400`, and `guides.size() == 1`.
  - `tst_uisettings::snapEnabledDefaultsOnAndPersists`: a fresh storage → `true`. After
    `setSnapEnabled(false)`, a new `UiSettings` on the same storage → `false`. The signal is emitted once.
- [ ] **Step 2:** Run `./bt.sh -R "snapping|uisettings"`. Expected: FAIL (build).
- [ ] **Step 3:** Implement the wrapper and the setting. Register `snapper` in `main.cpp`. In
  `Toolbar.qml`, add after the Realtime/Simulation control:
  `Btn { text: "Snap"; checked: uiSettings.snapEnabled; tip: "Align to nearby objects while dragging"; onClicked: uiSettings.snapEnabled = !uiSettings.snapEnabled }`.
  Match the existing `Btn` usage; check how `Btn` shows `checked`.
- [ ] **Step 4:** Run the same command. Expected: PASS.
- [ ] **Step 5:** Commit: `feat(app): snap toggle and QML snap helper`.

### Task 3: Drags, resize, box drawing and guide lines in QML

**Files:**
- Modify:
  - `qml/Main.qml`: drag API, replacing `moveSelection` at line 142
  - `qml/DeviceItem.qml`: drag handler at about lines 105–126
  - `qml/AnnotationItem.qml`: `Grip` at about lines 25–53, resize `Handle` at about lines 90–106
  - `qml/Workspace.qml`: rect gathering, box rubber band at about lines 150–196, guide layer inside
    `worldLayer`

**Interfaces — Consumes:** `snapper.move` and `snapper.resize`, `uiSettings.snapEnabled`. **Produces**, in
`Main.qml` on `app`:
- `property var snapGuides: []` (a list of `{x1, y1, x2, y2}`)
- `function beginDrag(deviceIds, annotationIds)`: records each moving item's start geometry, the moving
  bounding rectangle and kind (Box if any annotation in it is a box), and the targets. Targets are every
  device and annotation not in the moving lists, as returned by `workspace.snapRect(...)`.
- `function dragTo(dx, dy)`: dx/dy is the total offset since press.
  - If `uiSettings.snapEnabled`, it replaces dx/dy with `snapper.move(..., 8 / workspace.zoom)` and sets
    `snapGuides`.
  - Otherwise it clears `snapGuides`.
  - It then sets each device with `setPosition(start + d)` and each annotation with
    `setGeometry(start.x + dx, start.y + dy, w, h)`.
- `function endDrag()`: clears `snapGuides` and the drag state.
- In `Workspace.qml`:
  - `function deviceRect(d)` returns `Qt.rect(d.x-38, d.y-38, 76, 76)`.
  - `function annotationRect(id)` uses the repeater item's x, y, width and height, so text uses its label
    size.

- [ ] **Step 1:** Remove `moveSelection`. Its only callers are the two drag handlers. In
  `DeviceItem.qml`:
  - on press, remember the world press point;
  - on the first move past 4 px, call `beginDrag`. It gets the selection if this device is selected and
    `selectionCount > 1`, otherwise just `[deviceId]`;
  - on every move, call `dragTo(p - press)`;
  - on release or cancel after a move, call `endDrag()`.

  Do the same in the annotation `Grip`. The cable tool path is unchanged.
- [ ] **Step 2:** Resize handles. Compute the proposed rectangle exactly as today. If snapping is on, pass
  it through `snapper.resize` with the dragged edges (`atLeft` → left, otherwise right; `atTop` → top,
  otherwise bottom) and the targets (every annotation except this one, plus devices), then
  `setGeometry`. Set `app.snapGuides` and clear it on release.
- [ ] **Step 3:** Box drawing (`mode === "box"`). Convert the band to world coordinates, snap the edges the
  pointer moved (left if `mouse.x < start.x`, otherwise right; the same for top and bottom) with
  `snapper.resize`, then convert back for the band. On release, create the box from the snapped world
  rectangle. Clear guides on release and cancel.
- [ ] **Step 4:** Guide layer. As the last child of `worldLayer`, add a `Repeater` over `app.snapGuides`
  that draws each segment as a `Rectangle`:
  - thickness `1 / root.zoom`;
  - colour `Theme.accent`;
  - a horizontal segment when y1 == y2, otherwise vertical;
  - `z` above devices.
- [ ] **Step 5:** Build and run the full suite with `./bt.sh`. Expected: `100% tests passed`.
- [ ] **Step 6:** Manual check. Launch `build/dev/apppackettracer.app` and open a few devices, a text and
  two boxes, then check:
  - the user's example: two routers line up on X, with a guide;
  - dragging away releases the snap;
  - a device inside a box snaps to the centre lines and to 16 px from the edges;
  - box edges snap to each other when moving, resizing and drawing;
  - a multi-selection snaps as a whole;
  - the Snap button turns all of it off;
  - the feel is the same at zoom 0.4 and 2.5.

  Take a `--screenshot` if useful.
- [ ] **Step 7:** Commit: `feat(qml): alignment snapping while dragging, resizing and drawing boxes`.
