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
// - An Object (device, text, or a selection without boxes) snaps to other objects' lines on the same
//   side only (min to min, centre to centre, max to max), and, for every box containing its proposed
//   centre, to the box's centre line and to its edges inset by kInset.
// - A Box (box, or a selection with a box) snaps to other boxes only: any edge to any edge, centre to
//   centre.
// - The nearest candidate within the threshold wins. Ties go to the first target in list order, and
//   within one target to its centre line, then its min line, then its max line.
// - Empty rectangles (zero width or height) never snap and never attract.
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
// Only the dragged edges snap, to box targets' edges. An axis whose snap would make the rectangle
// smaller than kMinBoxSize is left as proposed.
Result snapResize(const QRectF &proposed, Qt::Edges dragged,
                  const QList<Target> &targets, qreal threshold);
}
