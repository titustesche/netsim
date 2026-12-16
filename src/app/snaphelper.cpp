#include "app/snaphelper.h"

#include "app/snapping.h"

namespace {
QList<snap::Target> toTargets(const QVariantList &list)
{
    QList<snap::Target> out;
    out.reserve(list.size());
    for (const QVariant &v : list) {
        const QVariantMap m = v.toMap();
        out.append({QRectF(m.value("x").toReal(), m.value("y").toReal(), m.value("width").toReal(),
                           m.value("height").toReal()),
                    m.value("box").toBool() ? snap::Kind::Box : snap::Kind::Object});
    }
    return out;
}

QVariantList toGuides(const QList<snap::Guide> &guides)
{
    QVariantList out;
    out.reserve(guides.size());
    for (const snap::Guide &g : guides) {
        const QLineF &l = g.line;
        out.append(QVariantMap{{"x1", l.x1()}, {"y1", l.y1()}, {"x2", l.x2()}, {"y2", l.y2()},
                               {"kind", g.kind == snap::Guide::Spacing ? "spacing" : "align"}});
    }
    return out;
}
} // namespace

QVariantMap SnapHelper::move(QRectF moving, bool movingIsBox, QPointF proposed,
                             const QVariantList &targets, qreal threshold) const
{
    const snap::Result r = snap::snapMove(moving, movingIsBox ? snap::Kind::Box : snap::Kind::Object,
                                          proposed, toTargets(targets), threshold);
    return {{"dx", r.delta.x()}, {"dy", r.delta.y()}, {"guides", toGuides(r.guides)}};
}

QVariantMap SnapHelper::resize(QRectF proposed, bool left, bool right, bool top, bool bottom,
                               const QVariantList &targets, qreal threshold) const
{
    Qt::Edges edges;
    if (left)
        edges |= Qt::LeftEdge;
    if (right)
        edges |= Qt::RightEdge;
    if (top)
        edges |= Qt::TopEdge;
    if (bottom)
        edges |= Qt::BottomEdge;
    const snap::Result r = snap::snapResize(proposed, edges, toTargets(targets), threshold);
    return {{"x", r.rect.x()}, {"y", r.rect.y()}, {"width", r.rect.width()}, {"height", r.rect.height()},
            {"guides", toGuides(r.guides)}};
}
