#pragma once

#include <QLineF>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <qnamespace.h>

// Alignment snapping ("smart guides"): pure functions, no state, no knowledge of the topology.
// All coordinates are world coordinates; the caller passes the threshold in world units
// (8 screen px / zoom).
//
// Rules, per axis (X and Y independently):
// - An Object (device, text, or a selection without boxes) snaps to other objects' lines: any edge to
//   any edge (min or max), centre to centre; and, for every box containing its proposed centre, to the
//   box's centre line and to its edges inset by kInset.
// - A Box (box, or a selection with a box) snaps to other boxes only: any edge to any edge, centre to
//   centre.
// - Equal spacing (moves only): among the targets of the same kind whose range on the other axis
//   overlaps the moving rectangle, the moving rectangle lands midway between its nearest neighbours on
//   either side, or at the same gap past its nearest neighbour as that neighbour's pair has.
// - The nearest candidate within the threshold wins. Ties go to the first target in list order, within
//   one target to its centre line, then its min line, then its max line, and alignment before spacing.
// - Every candidate whose offset is within kSameOffset of the winning one contributes its guide.
// - Empty rectangles (zero width or height) never snap and never attract.
namespace snap {
enum class Kind { Object, Box };
struct Target { QRectF rect; Kind kind; };
struct Guide {
    // Align: a line the moving rectangle lines up on. It runs from the moving rectangle's centre to the
    // farthest matched target's centre (on the other axis), or across the whole box for a box's centre
    // or inset line.
    // Spacing: one segment across one of the equal gaps, at the middle of the two sides' overlap.
    enum Kind { Align, Spacing };
    QLineF line;
    Kind kind = Align;
    bool operator==(const Guide &o) const { return kind == o.kind && line == o.line; }
};
struct Result {
    QPointF delta;       // snapMove: snapped delta; snapResize: unused (0,0)
    QRectF rect;         // the resulting rectangle
    QList<Guide> guides; // world space; X-axis guides first, then Y
};
constexpr qreal kInset = 16, kMinBoxSize = 24, kSameOffset = 0.5;
Result snapMove(const QRectF &moving, Kind kind, QPointF proposed,
                const QList<Target> &targets, qreal threshold);
// Only the dragged edges snap, to box targets' edges (no spacing). An axis whose snap would make the
// rectangle smaller than kMinBoxSize is left as proposed.
Result snapResize(const QRectF &proposed, Qt::Edges dragged,
                  const QList<Target> &targets, qreal threshold);
}
