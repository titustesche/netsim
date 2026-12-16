#include "app/snaphelper.h"
#include "app/snapping.h"

#include <QtTest>
#include <algorithm>
#include <cmath>

using snap::Guide;
using snap::Kind;
using snap::Target;

namespace {
// A device's snap rectangle: the 76x76 halo square centred on its position.
QRectF dev(qreal cx, qreal cy) { return {cx - 38, cy - 38, 76, 76}; }
Target object(const QRectF &r) { return {r, Kind::Object}; }
Target box(const QRectF &r) { return {r, Kind::Box}; }
QList<QLineF> lines(const snap::Result &r)
{
    QList<QLineF> out;
    for (const Guide &g : r.guides)
        out << g.line;
    return out;
}
bool allOfKind(const snap::Result &r, Guide::Kind kind)
{
    return std::all_of(r.guides.begin(), r.guides.end(), [kind](const Guide &g) { return g.kind == kind; });
}
} // namespace

class TestSnapping : public QObject {
    Q_OBJECT
private slots:
    void userExampleSnapsX()
    {
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, {object(dev(20, 566))}, 8);
        QCOMPARE(r.delta, QPointF(20, 400));
        QCOMPARE(r.rect, dev(20, 400));
        // same size: the centre, left and right lines all match, each from centre to centre
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(20, 400, 20, 566), QLineF(-18, 400, -18, 566),
                                          QLineF(58, 400, 58, 566)}));
        QVERIFY(allOfKind(r, Guide::Align));
    }
    void userExampleSnapsY()
    {
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {400, 23}, {object(dev(566, 20))}, 8);
        QCOMPARE(r.delta, QPointF(400, 20));
        QCOMPARE(r.guides.size(), 3);
        QCOMPARE(r.guides[0].line, QLineF(400, 20, 566, 20));
    }
    void releasesBeyondThreshold()
    {
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {29, 400}, {object(dev(20, 566))}, 8);
        QCOMPARE(r.delta, QPointF(29, 400));
        QCOMPARE(r.rect, dev(29, 400));
        QVERIFY(r.guides.isEmpty());
    }
    void thresholdIsCallersUnit()
    {
        const QList<Target> targets{object(dev(20, 566))};
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, targets, 2).delta, QPointF(23, 400));
        // 6 world px apart: snaps at zoom 0.5 (8 / 0.5 = 16), not at zoom 2 (8 / 2 = 4).
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {26, 400}, targets, 8 / 0.5).delta, QPointF(20, 400));
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {26, 400}, targets, 8 / 2.0).delta, QPointF(26, 400));
    }
    void textEdgesSnapToBothSides()
    {
        const QList<Target> text{object({100, 0, 60, 20})};
        const QRectF moving(0, 200, 20, 20);
        // left 103 -> left 100
        QCOMPARE(snap::snapMove(moving, Kind::Object, {103, 0}, text, 8).delta, QPointF(100, 0));
        // left 163 -> the text's right edge 160 (opposite edges snap too, as in PowerPoint)
        const auto r = snap::snapMove(moving, Kind::Object, {163, 0}, text, 8);
        QCOMPARE(r.delta, QPointF(160, 0));
        QCOMPARE(lines(r), QList<QLineF>{QLineF(160, 10, 160, 210)});
        // right 157 -> right 160
        QCOMPARE(snap::snapMove(moving, Kind::Object, {137, 0}, text, 8).delta, QPointF(140, 0));
        // right 97 -> the text's left edge 100
        QCOMPARE(snap::snapMove(moving, Kind::Object, {77, 0}, text, 8).delta, QPointF(80, 0));
    }
    void objectTopSnapsToBottom()
    {
        // a device's top edge 41 lands on the other device's bottom edge 38
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {200, 79}, {object(dev(0, 0))}, 8);
        QCOMPARE(r.delta, QPointF(200, 76));
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0].line, QLineF(0, 38, 200, 38)); // from centre to centre, no overhang
        QCOMPARE(r.guides[0].kind, Guide::Align);
        // and a bottom edge onto a top edge
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {200, -74}, {object(dev(0, 0))}, 8).delta,
                 QPointF(200, -76));
    }
    void guideEndsAtCentres()
    {
        // centre snap to x 20; the line runs from the moving centre (y 430) to the farthest matched
        // target's centre (y 850), with no overhang past either
        const QList<Target> targets{object(dev(20, 566)), object({10, 800, 20, 100})};
        const auto r = snap::snapMove({0, 0, 60, 60}, Kind::Object, {-7, 400}, targets, 8);
        QCOMPARE(r.delta, QPointF(-10, 400));
        QCOMPARE(lines(r), QList<QLineF>{QLineF(20, 430, 20, 850)});
    }
    void sameSizeRowShowsThreeGuides()
    {
        // same-size devices aligned on Y: top, centre and bottom lines together, from centre to centre
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {200, 3}, {object(dev(0, 0))}, 8);
        QCOMPARE(r.delta, QPointF(200, 0));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(0, 0, 200, 0), QLineF(0, -38, 200, -38), QLineF(0, 38, 200, 38)}));
        QVERIFY(allOfKind(r, Guide::Align));
        // lines within half a pixel of the winning offset show too; one 1.2 px off does not
        const auto near = snap::snapMove({0, 0, 20, 20}, Kind::Object, {100, 3},
                                         {object({0, 0, 20, 20}), object({-100, 0.4, 40, 40}),
                                          object({-200, -0.8, 40, 40})},
                                         8);
        QCOMPARE(near.delta, QPointF(100, 0.4)); // the top at 0.4 is nearest (2.6 away)
        QCOMPARE(lines(near), (QList<QLineF>{QLineF(10, 10, 110, 10), QLineF(-80, 0, 110, 0),
                                             QLineF(10, 20, 110, 20), QLineF(-80, 0.4, 110, 0.4)}));
    }
    void spacingBetweenTwo()
    {
        // "the object is now exactly in the middle of object A and B": equal gaps on both sides
        const QList<Target> targets{object(dev(0, 0)), object(dev(300, 0))};
        auto r = snap::snapMove(dev(0, 0), Kind::Object, {147, 20}, targets, 8);
        QCOMPARE(r.delta, QPointF(150, 20));
        // one segment across each gap, at the middle of the overlap on the other axis (y -18..38)
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(38, 10, 112, 10), QLineF(188, 10, 262, 10)}));
        QVERIFY(allOfKind(r, Guide::Spacing));
        // the same in a column
        r = snap::snapMove(dev(0, 0), Kind::Object, {20, 153}, {object(dev(0, 0)), object(dev(0, 300))}, 8);
        QCOMPARE(r.delta, QPointF(20, 150));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(10, 38, 10, 112), QLineF(10, 188, 10, 262)}));
        // spacing competes with alignment by distance: a centre line 2 px away beats the spacing 3 px away
        r = snap::snapMove(dev(0, 0), Kind::Object, {147, 20}, targets + QList<Target>{object(dev(149, 500))}, 8);
        QCOMPARE(r.delta, QPointF(149, 20));
        QVERIFY(allOfKind(r, Guide::Align));
    }
    void spacingBeyondPair()
    {
        // A and B are 124 apart; the moving device lands 124 past B on the right ...
        const QList<Target> targets{object(dev(0, 0)), object(dev(200, 0))};
        auto r = snap::snapMove(dev(0, 0), Kind::Object, {397, 20}, targets, 8);
        QCOMPARE(r.delta, QPointF(400, 20));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(38, 0, 162, 0), QLineF(238, 10, 362, 10)}));
        QVERIFY(allOfKind(r, Guide::Spacing));
        // ... and 124 before A on the left
        r = snap::snapMove(dev(0, 0), Kind::Object, {-203, 20}, targets, 8);
        QCOMPARE(r.delta, QPointF(-200, 20));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(-162, 10, -38, 10), QLineF(38, 0, 162, 0)}));
        // boxes space out against boxes
        r = snap::snapMove({0, 0, 50, 50}, Kind::Box, {218, 0}, {box({0, 0, 50, 50}), box({110, 0, 50, 50})}, 8);
        QCOMPARE(r.delta, QPointF(220, 0));
    }
    void spacingIgnoresNonOverlapping()
    {
        // B is not in the same row as the moving device: no "between" snap
        auto r = snap::snapMove(dev(0, 0), Kind::Object, {147, 20}, {object(dev(0, 0)), object(dev(300, 200))}, 8);
        QCOMPARE(r.delta, QPointF(147, 20));
        QVERIFY(r.guides.isEmpty());
        // nor beyond a pair whose second member is out of the row
        r = snap::snapMove(dev(0, 0), Kind::Object, {397, 20}, {object(dev(0, 200)), object(dev(200, 0))}, 8);
        QCOMPARE(r.delta, QPointF(397, 20));
        // a box is no spacing neighbour for an object, nor an object for a box
        r = snap::snapMove(dev(0, 0), Kind::Object, {147, 20}, {object(dev(0, 0)), box({262, -38, 76, 76})}, 8);
        QCOMPARE(r.delta, QPointF(147, 20));
        r = snap::snapMove({0, 0, 50, 50}, Kind::Box, {218, 0}, {object({0, 0, 50, 50}), box({110, 0, 50, 50})}, 8);
        QCOMPARE(r.delta, QPointF(218, 0));
        // and resizing never snaps to spacing
        const auto z = snap::snapResize({220, 0, 47, 50}, Qt::RightEdge,
                                        {box({0, 0, 50, 50}), box({110, 0, 50, 50}), box({330, 0, 50, 50})}, 8);
        QCOMPARE(z.rect, QRectF(220, 0, 47, 50));
    }
    void insideBoxCentreAndInsets()
    {
        const QList<Target> frame{box({0, 0, 400, 300})};
        // centre (198, 150) -> (200, 150): both box centre lines, each spanning the whole box
        auto r = snap::snapMove(dev(0, 0), Kind::Object, {198, 150}, frame, 8);
        QCOMPARE(r.delta, QPointF(200, 150));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(200, 0, 200, 300), QLineF(0, 150, 400, 150)}));
        // left edge 19 -> 16 (inset)
        r = snap::snapMove(dev(0, 0), Kind::Object, {57, 100}, frame, 8);
        QCOMPARE(r.delta, QPointF(54, 100));
        QCOMPARE(lines(r), QList<QLineF>{QLineF(16, 0, 16, 300)});
        // right edge 386 -> 384 (inset)
        r = snap::snapMove(dev(0, 0), Kind::Object, {348, 100}, frame, 8);
        QCOMPARE(r.delta, QPointF(346, 100));
        QCOMPARE(r.guides[0].line, QLineF(384, 0, 384, 300));
        // top 13 -> 16, bottom 287 -> 284
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {100, 51}, frame, 8).delta, QPointF(100, 54));
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {100, 249}, frame, 8).delta, QPointF(100, 246));
    }
    void outsideBoxNoInset()
    {
        const QList<Target> frame{box({0, 0, 400, 300})};
        // centre (198, 310) lies below the box: its centre line x 200 does not attract
        auto r = snap::snapMove(dev(0, 0), Kind::Object, {198, 310}, frame, 8);
        QCOMPARE(r.delta, QPointF(198, 310));
        QVERIFY(r.guides.isEmpty());
        // a wide object whose left edge is 1 px from the inset line, but whose centre (267, 320) is outside
        r = snap::snapMove({0, 0, 500, 40}, Kind::Object, {17, 300}, frame, 8);
        QCOMPARE(r.delta, QPointF(17, 300));
        // and the box's own edges are no targets for an object outside it
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {-40, 500}, frame, 8).delta, QPointF(-40, 500));
    }
    void boxEdgesAnyPairing()
    {
        const QList<Target> targets{box({0, 0, 100, 100}),
                                    object({103, 500, 10, 10}),  // would match the left edge exactly
                                    object({500, -4, 10, 10})}; // would match the top edge exactly
        const QRectF moving(200, 200, 50, 50);
        // left 103 -> 100 (left to right), top -4 -> 0 (top to top); devices and texts ignored
        auto r = snap::snapMove(moving, Kind::Box, {-97, -204}, targets, 8);
        QCOMPARE(r.delta, QPointF(-100, -200));
        QCOMPARE(r.rect, QRectF(100, 0, 50, 50));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(100, 25, 100, 50), QLineF(50, 0, 125, 0)}));
        // right -3 -> 0 (right to left)
        QCOMPARE(snap::snapMove(moving, Kind::Box, {-253, 300}, targets, 8).delta, QPointF(-250, 300));
        // right 98 -> 100 (right to right)
        QCOMPARE(snap::snapMove(moving, Kind::Box, {-152, 300}, targets, 8).delta, QPointF(-150, 300));
        // left 3 -> 0 (left to left)
        QCOMPARE(snap::snapMove(moving, Kind::Box, {-197, 300}, targets, 8).delta, QPointF(-200, 300));
    }
    void boxCentreToCentre()
    {
        // centre x 52 -> 50; edges 22 and 82 are far from 0 and 100
        const auto r = snap::snapMove({200, 200, 60, 60}, Kind::Box, {-178, 100}, {box({0, 0, 100, 100})}, 8);
        QCOMPARE(r.delta, QPointF(-180, 100));
        QCOMPARE(lines(r), QList<QLineF>{QLineF(50, 50, 50, 330)});
        // a box ignores the inset and centre lines of a box it sits in
        QCOMPARE(snap::snapMove({0, 0, 50, 50}, Kind::Box, {19, 300}, {box({0, 0, 400, 400})}, 8).delta,
                 QPointF(19, 300));
    }
    void insideSmallBoxNearestWins()
    {
        // In a 104 box, a 68-wide object has its left inset (16), centre (52) and right inset (88) all
        // lined up when its left edge is at 16..20.
        const QList<Target> frame{box({0, 0, 104, 104})};
        const QRectF moving(0, 0, 68, 68);
        auto x = [&](qreal left) { return snap::snapMove(moving, Kind::Object, {left, 30}, frame, 8).delta.x(); };
        QCOMPARE(x(16.8), 16.0); // left inset is nearest (0.8 vs 1.2 vs 3.2)
        QCOMPARE(x(19.6), 20.0); // right inset is nearest (0.4)
        QCOMPARE(x(17.0), 18.0); // left inset and centre tie at 1: the centre comes first
        QCOMPARE(x(19.0), 18.0); // centre and right inset tie at 1: the centre comes first
        QCOMPARE(x(17.0), 18.0); // and the same input always gives the same answer
    }
    void nestedBoxesBothCount()
    {
        const QList<Target> frames{box({0, 0, 400, 400}), box({5, 5, 300, 300})};
        const QRectF moving(0, 0, 100, 100); // centre lands inside both boxes
        // left 19: outer inset 16 is 3 away, inner inset 21 is 2 away -> inner
        auto r = snap::snapMove(moving, Kind::Object, {19, 200}, frames, 8);
        QCOMPARE(r.delta, QPointF(21, 200));
        QCOMPARE(lines(r), QList<QLineF>{QLineF(21, 5, 21, 305)});
        // left 18: outer is 2 away, inner 3 -> outer
        r = snap::snapMove(moving, Kind::Object, {18, 200}, frames, 8);
        QCOMPARE(r.delta, QPointF(16, 200));
        QCOMPARE(r.guides[0].line, QLineF(16, 0, 16, 400));
    }
    void noTargetsKeepsProposal()
    {
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, {}, 8);
        QCOMPARE(r.delta, QPointF(23, 400));
        QCOMPARE(r.rect, dev(23, 400));
        QVERIFY(r.guides.isEmpty());
        const auto b = snap::snapMove({0, 0, 50, 50}, Kind::Box, {7, 9}, {}, 8);
        QCOMPARE(b.delta, QPointF(7, 9));
        const auto s = snap::snapResize({0, 0, 50, 50}, Qt::RightEdge | Qt::BottomEdge, {}, 8);
        QCOMPARE(s.rect, QRectF(0, 0, 50, 50));
        QCOMPARE(s.delta, QPointF());
        QVERIFY(s.guides.isEmpty());
    }
    void zeroSizeRectIsSafe()
    {
        // an empty text being moved keeps the proposal, even right next to a target line
        const QList<Target> text{object({0, 0, 60, 20})};
        auto r = snap::snapMove({0, 0, 0, 0}, Kind::Object, {2, 1}, text, 8);
        QCOMPARE(r.delta, QPointF(2, 1));
        QVERIFY(r.guides.isEmpty());
        r = snap::snapMove({0, 0, 0, 20}, Kind::Object, {2, 1}, text, 8); // width 0, height of a line
        QCOMPARE(r.delta, QPointF(2, 1));
        // an empty text as a target attracts nothing
        r = snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, {object({20, 566, 0, 0}), object({-18, 900, 0, 20})},
                           8);
        QCOMPARE(r.delta, QPointF(23, 400));
        QVERIFY(r.guides.isEmpty());
        // a zero-size box neither contains an object nor attracts a box
        QCOMPARE(snap::snapMove(dev(0, 0), Kind::Object, {2, 2}, {box({0, 0, 0, 0})}, 8).delta, QPointF(2, 2));
        QCOMPARE(snap::snapMove({0, 0, 10, 10}, Kind::Box, {2, 2}, {box({0, 0, 0, 0})}, 8).delta, QPointF(2, 2));
        QVERIFY(std::isfinite(r.rect.x()) && std::isfinite(r.rect.y()));
    }
    void resizeOnlyDraggedEdges()
    {
        const QList<Target> targets{box({300, 0, 50, 50})};
        // the right edge 297 snaps to the target's left edge 300; the top edge also lines up but isn't dragged
        auto r = snap::snapResize({200, 0, 97, 50}, Qt::RightEdge, targets, 8);
        QCOMPARE(r.rect, QRectF(200, 0, 100, 50));
        QCOMPARE(r.delta, QPointF());
        // side by side at the same height: the centres coincide on Y, so the line has no length
        QCOMPARE(lines(r), QList<QLineF>{QLineF(300, 25, 300, 25)});
        // the undragged left edge (200) never moves to a target edge at 203
        r = snap::snapResize({200, 0, 97, 50}, Qt::RightEdge, {box({203, 100, 50, 50})}, 8);
        QCOMPARE(r.rect, QRectF(200, 0, 97, 50));
        QVERIFY(r.guides.isEmpty());
        // the left and top edges dragged: left 296 -> 300 (left to left), top 53 -> 50 (top to bottom)
        r = snap::snapResize({296, 53, 100, 100}, Qt::LeftEdge | Qt::TopEdge, targets, 8);
        QCOMPARE(r.rect, QRectF(300, 50, 96, 103));
        QCOMPARE(r.guides.size(), 2);
        // devices and texts are no targets for a box edge
        r = snap::snapResize({200, 0, 97, 50}, Qt::RightEdge, {object({300, 500, 10, 10})}, 8);
        QCOMPARE(r.rect, QRectF(200, 0, 97, 50));
    }
    void resizeKeepsMinimumSize()
    {
        const QList<Target> targets{box({150, 300, 54, 50})}; // edges at x 150 and 204
        // the left edge 200 -> 204 would leave a width of 20: no snap on X
        auto r = snap::snapResize({200, 0, 24, 50}, Qt::LeftEdge, targets, 8);
        QCOMPARE(r.rect, QRectF(200, 0, 24, 50));
        QVERIFY(r.guides.isEmpty());
        // with room to spare, the same snap happens (width 30 -> 26)
        r = snap::snapResize({200, 0, 30, 50}, Qt::LeftEdge, targets, 8);
        QCOMPARE(r.rect, QRectF(204, 0, 26, 50));
        // exactly the minimum is allowed (width 28 -> 24)
        r = snap::snapResize({200, 0, 28, 50}, Qt::LeftEdge, targets, 8);
        QCOMPARE(r.rect, QRectF(204, 0, 24, 50));
        QCOMPARE(snap::kMinBoxSize, 24.0);
    }
    void guideMatchedKindOnly()
    {
        // centre snap to x 20; a text whose left edge is at 20 (and a device whose left edge is) don't extend it
        // (the same-size device also matches on its left and right edges; the right line at 58 skips
        // the device whose centre, not edge, is at 58)
        const QList<Target> targets{object(dev(20, 566)), object({20, 1000, 60, 20}), object(dev(58, -500))};
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, targets, 8);
        QCOMPARE(r.delta, QPointF(20, 400));
        QCOMPARE(lines(r), (QList<QLineF>{QLineF(20, 400, 20, 566), QLineF(-18, 400, -18, 566),
                                          QLineF(58, 400, 58, 566)}));
        // an edge snap takes every target with any edge on the line, and only those
        const auto e = snap::snapMove({0, 0, 20, 20}, Kind::Object, {22, 300},
                                      {object({20, 1000, 60, 20}), object({-40, -100, 60, 20}),
                                       object({30, 2000, 60, 20})},
                                      8);
        QCOMPARE(e.delta, QPointF(20, 300));
        // left to left and left to right land on the same line: one guide, to the farthest centre each way
        QCOMPARE(lines(e), QList<QLineF>{QLineF(20, -90, 20, 1010)});
    }
    void helperRoundTrip()
    {
        const SnapHelper helper;
        const QVariantList targets{QVariantMap{{"x", 20 - 38}, {"y", 566 - 38}, {"width", 76}, {"height", 76},
                                               {"box", false}}};
        const QVariantMap r = helper.move(dev(0, 0), false, {23, 400}, targets, 8);
        QCOMPARE(r.value("dx").toReal(), 20.0);
        QCOMPARE(r.value("dy").toReal(), 400.0);
        const QVariantList guides = r.value("guides").toList();
        QCOMPARE(guides.size(), 3); // centre, left and right of same-size devices
        const QVariantMap g = guides[0].toMap();
        QCOMPARE(g.value("x1").toReal(), 20.0);
        QCOMPARE(g.value("y1").toReal(), 400.0);
        QCOMPARE(g.value("x2").toReal(), 20.0);
        QCOMPARE(g.value("y2").toReal(), 566.0);
        QCOMPARE(g.value("kind").toString(), QStringLiteral("align"));
        // equal spacing between two devices comes back as "spacing" guides
        const auto device = [](qreal cx) {
            return QVariantMap{{"x", cx - 38}, {"y", -38}, {"width", 76}, {"height", 76}, {"box", false}};
        };
        const QVariantMap s = helper.move(dev(0, 0), false, {147, 20}, {device(0), device(300)}, 8);
        QCOMPARE(s.value("dx").toReal(), 150.0);
        const QVariantList spacing = s.value("guides").toList();
        QCOMPARE(spacing.size(), 2);
        QCOMPARE(spacing[0].toMap().value("kind").toString(), QStringLiteral("spacing"));
        QCOMPARE(spacing[0].toMap().value("x1").toReal(), 38.0);
        QCOMPARE(spacing[0].toMap().value("x2").toReal(), 112.0);
        // resize: the dragged right edge snaps to a box's left edge
        const QVariantList boxes{QVariantMap{{"x", 300}, {"y", 0}, {"width", 50}, {"height", 50}, {"box", true}}};
        const QVariantMap z = helper.resize({200, 0, 97, 50}, false, true, false, false, boxes, 8);
        QCOMPARE(z.value("x").toReal(), 200.0);
        QCOMPARE(z.value("y").toReal(), 0.0);
        QCOMPARE(z.value("width").toReal(), 100.0);
        QCOMPARE(z.value("height").toReal(), 50.0);
        QCOMPARE(z.value("guides").toList().size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestSnapping)
#include "tst_snapping.moc"
