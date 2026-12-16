#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QVariantList>
#include <QVariantMap>

// QML bridge to the snap engine (snapping.h), exposed as the context property "snapper".
// Stateless: every call takes the moving rectangle, the targets and the threshold (world units).
class SnapHelper : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // targets: list of {x, y, width, height, box: bool}.
    // Returns {dx, dy, guides: [{x1, y1, x2, y2, kind: "align" | "spacing"}, ...]}.
    Q_INVOKABLE QVariantMap move(QRectF moving, bool movingIsBox, QPointF proposed,
                                 const QVariantList &targets, qreal threshold) const;
    // Returns {x, y, width, height, guides}.
    Q_INVOKABLE QVariantMap resize(QRectF proposed, bool left, bool right, bool top, bool bottom,
                                   const QVariantList &targets, qreal threshold) const;
};
