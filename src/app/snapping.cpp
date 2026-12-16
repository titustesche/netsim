#include "app/snapping.h"

#include <QtMath>
#include <array>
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
    // The extent and centre on the other axis.
    qreal otherMin(const QRectF &r) const { return vertical ? r.left() : r.top(); }
    qreal otherMax(const QRectF &r) const { return vertical ? r.right() : r.bottom(); }
    qreal otherCentre(const QRectF &r) const { return vertical ? r.center().x() : r.center().y(); }
    bool overlapsOther(const QRectF &a, const QRectF &b) const
    {
        return otherMin(a) < otherMax(b) && otherMin(b) < otherMax(a);
    }
    // A segment along this axis from `from` to `to`, at `other` on the other axis.
    QLineF along(qreal from, qreal to, qreal other) const
    {
        return vertical ? QLineF(other, from, other, to) : QLineF(from, other, to, other);
    }
    // A segment across this axis at `at`, from `lo` to `hi` on the other axis.
    QLineF across(qreal at, qreal lo, qreal hi) const
    {
        return vertical ? QLineF(lo, at, hi, at) : QLineF(at, lo, at, hi);
    }
};

enum class Source {
    Align,   // another object's or box's line
    BoxLine, // the centre or inset line of a box the moving thing is in; its guide spans the box
    Spacing, // equal gaps to the neighbours
};

// One gap of an equal-spacing snap, between two rectangles in axis order: target indices, or
// kMoving for the moving rectangle.
constexpr int kMoving = -1;
struct Gap { int before, after; };

// A moving line that may land on a target line.
struct Candidate {
    Line moving;
    qreal movingAt;
    qreal targetAt;
    Source source;
    int target = kMoving;      // Align, BoxLine: index into the target list
    std::array<Gap, 2> gaps{}; // Spacing: the gaps that end up equal
    qreal offset() const { return targetAt - movingAt; }
};

bool usable(const Target &t) { return !t.rect.isEmpty(); }

// The nearest candidate within the threshold (the first one wins ties): its offset is the snap. Every
// candidate whose offset is within kSameOffset of it, in list order, contributes a guide.
struct Snap {
    Candidate best;
    QList<Candidate> matched;
};

std::optional<Snap> nearest(const QList<Candidate> &candidates, qreal threshold)
{
    qsizetype best = -1;
    for (qsizetype i = 0; i < candidates.size(); ++i) {
        const qreal distance = qAbs(candidates[i].offset());
        if (distance <= threshold && (best < 0 || distance < qAbs(candidates[best].offset())))
            best = i;
    }
    if (best < 0)
        return std::nullopt;
    Snap out{candidates[best], {}};
    for (const Candidate &c : candidates) {
        if (qAbs(c.offset() - out.best.offset()) <= kSameOffset)
            out.matched << c;
    }
    return out;
}

QList<Candidate> alignCandidates(const QRectF &moved, Kind kind, const QList<Target> &targets, Axis axis)
{
    const qreal mn = axis.at(moved, Line::Min), c = axis.at(moved, Line::Centre), mx = axis.at(moved, Line::Max);
    QList<Candidate> out;
    for (int i = 0; i < targets.size(); ++i) {
        const Target &t = targets[i];
        if (!usable(t))
            continue;
        const qreal tMin = axis.at(t.rect, Line::Min), tC = axis.at(t.rect, Line::Centre),
                    tMax = axis.at(t.rect, Line::Max);
        if (t.kind == kind) { // object with object, box with box: any edge to any edge
            out << Candidate{Line::Centre, c, tC, Source::Align, i}
                << Candidate{Line::Min, mn, tMin, Source::Align, i} << Candidate{Line::Min, mn, tMax, Source::Align, i}
                << Candidate{Line::Max, mx, tMin, Source::Align, i} << Candidate{Line::Max, mx, tMax, Source::Align, i};
        } else if (kind == Kind::Object && t.kind == Kind::Box && t.rect.contains(moved.center())) {
            out << Candidate{Line::Centre, c, tC, Source::BoxLine, i}
                << Candidate{Line::Min, mn, tMin + kInset, Source::BoxLine, i}
                << Candidate{Line::Max, mx, tMax - kInset, Source::BoxLine, i};
        }
    }
    return out;
}

// Equal spacing among the same-kind targets in the moving rectangle's row (X) or column (Y).
QList<Candidate> spacingCandidates(const QRectF &moved, Kind kind, const QList<Target> &targets, Axis axis)
{
    QList<int> peers;
    for (int i = 0; i < targets.size(); ++i) {
        if (usable(targets[i]) && targets[i].kind == kind && axis.overlapsOther(targets[i].rect, moved))
            peers << i;
    }
    const auto lo = [&](int i) { return axis.at(targets[i].rect, Line::Min); };
    const auto hi = [&](int i) { return axis.at(targets[i].rect, Line::Max); };
    // The nearest peer ending at or before `limit`, and the nearest one starting at or after it.
    const auto before = [&](qreal limit) {
        int best = kMoving;
        for (int i : peers) {
            if (hi(i) <= limit && (best == kMoving || hi(i) > hi(best)))
                best = i;
        }
        return best;
    };
    const auto after = [&](qreal limit) {
        int best = kMoving;
        for (int i : peers) {
            if (lo(i) >= limit && (best == kMoving || lo(i) < lo(best)))
                best = i;
        }
        return best;
    };
    const qreal mn = axis.at(moved, Line::Min), c = axis.at(moved, Line::Centre), mx = axis.at(moved, Line::Max);
    const int b = before(c), a = after(c);
    QList<Candidate> out;
    if (b != kMoving && a != kMoving && lo(a) - hi(b) - (mx - mn) > 0) // midway between the two
        out << Candidate{Line::Centre, c, (hi(b) + lo(a)) / 2, Source::Spacing, kMoving,
                         {Gap{b, kMoving}, Gap{kMoving, a}}};
    if (b != kMoving) { // past the pair before it
        const int b2 = before(lo(b));
        if (b2 != kMoving && lo(b) - hi(b2) > 0)
            out << Candidate{Line::Min, mn, hi(b) + (lo(b) - hi(b2)), Source::Spacing, kMoving,
                             {Gap{b2, b}, Gap{b, kMoving}}};
    }
    if (a != kMoving) { // past the pair after it
        const int a2 = after(hi(a));
        if (a2 != kMoving && lo(a2) - hi(a) > 0)
            out << Candidate{Line::Max, mx, lo(a) - (lo(a2) - hi(a)), Source::Spacing, kMoving,
                             {Gap{kMoving, a}, Gap{a, a2}}};
    }
    return out;
}

// The guides for one matching candidate, given the rectangle where the moving thing ended up.
QList<Guide> guides(const Candidate &m, const QRectF &result, Kind aligned, const QList<Target> &targets, Axis axis)
{
    switch (m.source) {
    case Source::BoxLine: {
        const QRectF &frame = targets[m.target].rect;
        return {{axis.across(m.targetAt, axis.otherMin(frame), axis.otherMax(frame)), Guide::Align}};
    }
    case Source::Align: {
        // From the moving centre to the farthest centre of a target with a line of the matched kind there.
        qreal lo = axis.otherCentre(result), hi = lo;
        const auto on = [&](qreal v) { return qAbs(v - m.targetAt) <= kSameOffset; };
        for (const Target &t : targets) {
            if (!usable(t) || t.kind != aligned)
                continue;
            const bool matched = m.moving == Line::Centre
                ? on(axis.at(t.rect, Line::Centre))
                : on(axis.at(t.rect, Line::Min)) || on(axis.at(t.rect, Line::Max));
            if (matched) {
                lo = qMin(lo, axis.otherCentre(t.rect));
                hi = qMax(hi, axis.otherCentre(t.rect));
            }
        }
        return {{axis.across(m.targetAt, lo, hi), Guide::Align}};
    }
    case Source::Spacing: {
        QList<Guide> out;
        for (const Gap &g : m.gaps) {
            const QRectF &b = g.before == kMoving ? result : targets[g.before].rect;
            const QRectF &a = g.after == kMoving ? result : targets[g.after].rect;
            const qreal mid =
                (qMax(axis.otherMin(b), axis.otherMin(a)) + qMin(axis.otherMax(b), axis.otherMax(a))) / 2;
            out << Guide{axis.along(axis.at(b, Line::Max), axis.at(a, Line::Min), mid), Guide::Spacing};
        }
        return out;
    }
    }
    return {};
}

void addGuides(QList<Guide> *out, const std::optional<Snap> &snap, const QRectF &result, Kind aligned,
               const QList<Target> &targets, Axis axis)
{
    if (!snap)
        return;
    for (const Candidate &m : snap->matched) {
        for (const Guide &g : guides(m, result, aligned, targets, axis)) {
            if (!out->contains(g))
                *out << g;
        }
    }
}

} // namespace

Result snapMove(const QRectF &moving, Kind kind, QPointF proposed, const QList<Target> &targets, qreal threshold)
{
    Result r{proposed, moving.translated(proposed), {}};
    if (moving.isEmpty())
        return r;
    const Axis xAxis{false}, yAxis{true};
    // Alignment comes first, so it wins a tie with spacing.
    const auto candidates = [&](Axis axis) {
        return alignCandidates(r.rect, kind, targets, axis) + spacingCandidates(r.rect, kind, targets, axis);
    };
    const auto mx = nearest(candidates(xAxis), threshold);
    const auto my = nearest(candidates(yAxis), threshold);
    r.delta += QPointF(mx ? mx->best.offset() : 0, my ? my->best.offset() : 0);
    r.rect = moving.translated(r.delta);
    addGuides(&r.guides, mx, r.rect, kind, targets, xAxis);
    addGuides(&r.guides, my, r.rect, kind, targets, yAxis);
    return r;
}

Result snapResize(const QRectF &proposed, Qt::Edges dragged, const QList<Target> &targets, qreal threshold)
{
    Result r{{}, proposed, {}};
    if (proposed.isEmpty())
        return r;
    const auto snapAxis = [&](Axis axis, bool minDragged, bool maxDragged) -> std::optional<Snap> {
        QList<Candidate> candidates;
        const qreal mn = axis.at(proposed, Line::Min), mx = axis.at(proposed, Line::Max);
        for (int i = 0; i < targets.size(); ++i) {
            const Target &t = targets[i];
            if (!usable(t) || t.kind != Kind::Box)
                continue;
            const qreal tMin = axis.at(t.rect, Line::Min), tMax = axis.at(t.rect, Line::Max);
            if (minDragged)
                candidates << Candidate{Line::Min, mn, tMin, Source::Align, i}
                           << Candidate{Line::Min, mn, tMax, Source::Align, i};
            if (maxDragged)
                candidates << Candidate{Line::Max, mx, tMin, Source::Align, i}
                           << Candidate{Line::Max, mx, tMax, Source::Align, i};
        }
        auto m = nearest(candidates, threshold);
        if (!m)
            return m;
        const qreal size = m->best.moving == Line::Min ? mx - m->best.targetAt : m->best.targetAt - mn;
        if (size < kMinBoxSize)
            return std::nullopt;
        return m;
    };
    const auto mx = snapAxis(Axis{false}, dragged & Qt::LeftEdge, dragged & Qt::RightEdge);
    const auto my = snapAxis(Axis{true}, dragged & Qt::TopEdge, dragged & Qt::BottomEdge);
    if (mx && mx->best.moving == Line::Min)
        r.rect.setLeft(mx->best.targetAt);
    else if (mx)
        r.rect.setRight(mx->best.targetAt);
    if (my && my->best.moving == Line::Min)
        r.rect.setTop(my->best.targetAt);
    else if (my)
        r.rect.setBottom(my->best.targetAt);
    addGuides(&r.guides, mx, r.rect, Kind::Box, targets, Axis{false});
    addGuides(&r.guides, my, r.rect, Kind::Box, targets, Axis{true});
    return r;
}

} // namespace snap
