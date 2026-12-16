#include "app/snapping.h"

#include <QtMath>
#include <optional>

namespace snap {
namespace {

enum class Line { Min, Centre, Max };

// One axis of a rectangle: X (left/centre/right) or Y (top/centre/bottom).
struct Axis {
    bool vertical; // false: X axis, true: Y axis
    qreal at(const QRectF &r, Line line) const
    {
        switch (line) {
        case Line::Min: return vertical ? r.top() : r.left();
        case Line::Centre: return vertical ? r.center().y() : r.center().x();
        case Line::Max: return vertical ? r.bottom() : r.right();
        }
        return 0;
    }
    // The extent on the other axis.
    qreal otherMin(const QRectF &r) const { return vertical ? r.left() : r.top(); }
    qreal otherMax(const QRectF &r) const { return vertical ? r.right() : r.bottom(); }
};

// A moving line that may land on a target line. `boxLine` marks a box's centre or inset line (the
// moving thing is inside that box), whose guide spans the box rather than the aligned objects.
struct Candidate {
    Line moving;
    qreal movingAt;
    qreal targetAt;
    bool centre;
    bool boxLine;
    int source; // index into the target list
};

struct Match {
    Line moving;
    qreal offset; // to add to the moving line
    qreal coord;  // the snapped coordinate
    bool centre;
    bool boxLine;
    int source;
};

// The nearest candidate within the threshold; the first one wins ties.
std::optional<Match> nearest(const QList<Candidate> &candidates, qreal threshold)
{
    std::optional<Match> best;
    qreal bestDistance = 0;
    for (const Candidate &c : candidates) {
        const qreal distance = qAbs(c.targetAt - c.movingAt);
        if (distance > threshold || (best && distance >= bestDistance))
            continue;
        best = Match{c.moving, c.targetAt - c.movingAt, c.targetAt, c.centre, c.boxLine, c.source};
        bestDistance = distance;
    }
    return best;
}

bool usable(const Target &t) { return !t.rect.isEmpty(); }

QList<Candidate> moveCandidates(const QRectF &moved, Kind kind, const QList<Target> &targets, Axis axis)
{
    const qreal mn = axis.at(moved, Line::Min), c = axis.at(moved, Line::Centre), mx = axis.at(moved, Line::Max);
    QList<Candidate> out;
    for (int i = 0; i < targets.size(); ++i) {
        const Target &t = targets[i];
        if (!usable(t))
            continue;
        const qreal tMin = axis.at(t.rect, Line::Min), tC = axis.at(t.rect, Line::Centre),
                    tMax = axis.at(t.rect, Line::Max);
        if (kind == Kind::Object && t.kind == Kind::Object) {
            out << Candidate{Line::Centre, c, tC, true, false, i} << Candidate{Line::Min, mn, tMin, false, false, i}
                << Candidate{Line::Max, mx, tMax, false, false, i};
        } else if (kind == Kind::Object && t.kind == Kind::Box && t.rect.contains(moved.center())) {
            out << Candidate{Line::Centre, c, tC, true, true, i}
                << Candidate{Line::Min, mn, tMin + kInset, false, true, i}
                << Candidate{Line::Max, mx, tMax - kInset, false, true, i};
        } else if (kind == Kind::Box && t.kind == Kind::Box) {
            out << Candidate{Line::Centre, c, tC, true, false, i} << Candidate{Line::Min, mn, tMin, false, false, i}
                << Candidate{Line::Min, mn, tMax, false, false, i} << Candidate{Line::Max, mx, tMin, false, false, i}
                << Candidate{Line::Max, mx, tMax, false, false, i};
        }
    }
    return out;
}

// The guide for a snapped axis, given the rectangle where it ended up.
QLineF guide(const Match &m, const QRectF &result, Kind aligned, const QList<Target> &targets, Axis axis)
{
    qreal lo, hi;
    if (m.boxLine) {
        lo = axis.otherMin(targets[m.source].rect);
        hi = axis.otherMax(targets[m.source].rect);
    } else {
        lo = axis.otherMin(result);
        hi = axis.otherMax(result);
        const auto on = [&](qreal v) { return qAbs(v - m.coord) <= 0.5; };
        for (const Target &t : targets) {
            if (!usable(t) || t.kind != aligned)
                continue;
            const bool matched = m.centre ? on(axis.at(t.rect, Line::Centre))
                                          : on(axis.at(t.rect, Line::Min)) || on(axis.at(t.rect, Line::Max));
            if (matched) {
                lo = qMin(lo, axis.otherMin(t.rect));
                hi = qMax(hi, axis.otherMax(t.rect));
            }
        }
        lo -= kGuideOverhang;
        hi += kGuideOverhang;
    }
    return axis.vertical ? QLineF(lo, m.coord, hi, m.coord) : QLineF(m.coord, lo, m.coord, hi);
}

} // namespace

Result snapMove(const QRectF &moving, Kind kind, QPointF proposed, const QList<Target> &targets, qreal threshold)
{
    Result r{proposed, moving.translated(proposed), {}};
    if (moving.isEmpty())
        return r;
    const Axis xAxis{false}, yAxis{true};
    const auto mx = nearest(moveCandidates(r.rect, kind, targets, xAxis), threshold);
    const auto my = nearest(moveCandidates(r.rect, kind, targets, yAxis), threshold);
    r.delta += QPointF(mx ? mx->offset : 0, my ? my->offset : 0);
    r.rect = moving.translated(r.delta);
    if (mx)
        r.guides << guide(*mx, r.rect, kind, targets, xAxis);
    if (my)
        r.guides << guide(*my, r.rect, kind, targets, yAxis);
    return r;
}

Result snapResize(const QRectF &proposed, Qt::Edges dragged, const QList<Target> &targets, qreal threshold)
{
    Result r{{}, proposed, {}};
    if (proposed.isEmpty())
        return r;
    const auto snapAxis = [&](Axis axis, bool minDragged, bool maxDragged) -> std::optional<Match> {
        QList<Candidate> candidates;
        const qreal mn = axis.at(proposed, Line::Min), mx = axis.at(proposed, Line::Max);
        for (int i = 0; i < targets.size(); ++i) {
            const Target &t = targets[i];
            if (!usable(t) || t.kind != Kind::Box)
                continue;
            const qreal tMin = axis.at(t.rect, Line::Min), tMax = axis.at(t.rect, Line::Max);
            if (minDragged)
                candidates << Candidate{Line::Min, mn, tMin, false, false, i}
                           << Candidate{Line::Min, mn, tMax, false, false, i};
            if (maxDragged)
                candidates << Candidate{Line::Max, mx, tMin, false, false, i}
                           << Candidate{Line::Max, mx, tMax, false, false, i};
        }
        auto m = nearest(candidates, threshold);
        if (!m)
            return m;
        const qreal size = m->moving == Line::Min ? mx - m->coord : m->coord - mn;
        if (size < kMinBoxSize)
            return std::nullopt;
        return m;
    };
    const auto mx = snapAxis(Axis{false}, dragged & Qt::LeftEdge, dragged & Qt::RightEdge);
    const auto my = snapAxis(Axis{true}, dragged & Qt::TopEdge, dragged & Qt::BottomEdge);
    if (mx && mx->moving == Line::Min)
        r.rect.setLeft(mx->coord);
    else if (mx)
        r.rect.setRight(mx->coord);
    if (my && my->moving == Line::Min)
        r.rect.setTop(my->coord);
    else if (my)
        r.rect.setBottom(my->coord);
    if (mx)
        r.guides << guide(*mx, r.rect, Kind::Box, targets, Axis{false});
    if (my)
        r.guides << guide(*my, r.rect, Kind::Box, targets, Axis{true});
    return r;
}

} // namespace snap
