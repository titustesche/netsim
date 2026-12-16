#include "app/snaphelper.h"
#include "app/snapping.h"

#include <QtTest>
#include <cmath>

using snap::Kind;
using snap::Target;

namespace {
// A device's snap rectangle: the 76x76 halo square centred on its position.
QRectF dev(qreal cx, qreal cy) { return {cx - 38, cy - 38, 76, 76}; }
Target object(const QRectF &r) { return {r, Kind::Object}; }
Target box(const QRectF &r) { return {r, Kind::Box}; }
} // namespace

class TestSnapping : public QObject {
    Q_OBJECT
private slots:
    void userExampleSnapsX()
    {
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, {object(dev(20, 566))}, 8);
        QCOMPARE(r.delta, QPointF(20, 400));
        QCOMPARE(r.rect, dev(20, 400));
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(20, 400 - 38 - 8, 20, 566 + 38 + 8));
    }
    void userExampleSnapsY()
    {
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {400, 23}, {object(dev(566, 20))}, 8);
        QCOMPARE(r.delta, QPointF(400, 20));
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(400 - 38 - 8, 20, 566 + 38 + 8, 20));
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
    void textSameSideEdgeOnly()
    {
        const QList<Target> text{object({100, 0, 60, 20})};
        const QRectF moving(0, 200, 20, 20);
        // left 103 -> left 100
        QCOMPARE(snap::snapMove(moving, Kind::Object, {103, 0}, text, 8).delta, QPointF(100, 0));
        // left 163 is near the text's right edge 160, but left-to-right does not snap
        const auto r = snap::snapMove(moving, Kind::Object, {163, 0}, text, 8);
        QCOMPARE(r.delta, QPointF(163, 0));
        QVERIFY(r.guides.isEmpty());
        // right 157 -> right 160
        QCOMPARE(snap::snapMove(moving, Kind::Object, {137, 0}, text, 8).delta, QPointF(140, 0));
    }
    void insideBoxCentreAndInsets()
    {
        const QList<Target> frame{box({0, 0, 400, 300})};
        // centre (198, 150) -> (200, 150): both box centre lines, each spanning the whole box
        auto r = snap::snapMove(dev(0, 0), Kind::Object, {198, 150}, frame, 8);
        QCOMPARE(r.delta, QPointF(200, 150));
        QCOMPARE(r.guides.size(), 2);
        QCOMPARE(r.guides[0], QLineF(200, 0, 200, 300));
        QCOMPARE(r.guides[1], QLineF(0, 150, 400, 150));
        // left edge 19 -> 16 (inset)
        r = snap::snapMove(dev(0, 0), Kind::Object, {57, 100}, frame, 8);
        QCOMPARE(r.delta, QPointF(54, 100));
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(16, 0, 16, 300));
        // right edge 386 -> 384 (inset)
        r = snap::snapMove(dev(0, 0), Kind::Object, {348, 100}, frame, 8);
        QCOMPARE(r.delta, QPointF(346, 100));
        QCOMPARE(r.guides[0], QLineF(384, 0, 384, 300));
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
        QCOMPARE(r.guides.size(), 2);
        QCOMPARE(r.guides[0], QLineF(100, -8, 100, 108));
        QCOMPARE(r.guides[1], QLineF(-8, 0, 158, 0));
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
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(50, -8, 50, 368));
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
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(21, 5, 21, 305));
        // left 18: outer is 2 away, inner 3 -> outer
        r = snap::snapMove(moving, Kind::Object, {18, 200}, frames, 8);
        QCOMPARE(r.delta, QPointF(16, 200));
        QCOMPARE(r.guides[0], QLineF(16, 0, 16, 400));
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
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(300, -8, 300, 58));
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
        const QList<Target> targets{object(dev(20, 566)), object({20, 1000, 60, 20}), object(dev(58, -500))};
        const auto r = snap::snapMove(dev(0, 0), Kind::Object, {23, 400}, targets, 8);
        QCOMPARE(r.delta, QPointF(20, 400));
        QCOMPARE(r.guides.size(), 1);
        QCOMPARE(r.guides[0], QLineF(20, 354, 20, 612));
        // an edge snap takes every target with any edge on the line, and only those
        const auto e = snap::snapMove({0, 0, 20, 20}, Kind::Object, {22, 300},
                                      {object({20, 1000, 60, 20}), object({-40, -100, 60, 20}),
                                       object({30, 2000, 60, 20})},
                                      8);
        QCOMPARE(e.delta, QPointF(20, 300));
        QCOMPARE(e.guides.size(), 1);
        QCOMPARE(e.guides[0], QLineF(20, -108, 20, 1028));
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
        QCOMPARE(guides.size(), 1);
        const QVariantMap g = guides[0].toMap();
        QCOMPARE(g.value("x1").toReal(), 20.0);
        QCOMPARE(g.value("y1").toReal(), 400.0 - 38 - 8);
        QCOMPARE(g.value("x2").toReal(), 20.0);
        QCOMPARE(g.value("y2").toReal(), 566.0 + 38 + 8);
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
