#include "app/annotationobject.h"

#include <QColor>

AnnotationObject::AnnotationObject(int id, const QString &kind, QObject *parent)
    : QObject(parent), m_id(id), m_kind(kind)
{
}

void AnnotationObject::setColor(const QString &color)
{
    if (color == m_color || !QColor::isValidColorName(color))
        return;
    m_color = color;
    emit styleChanged();
    emit edited();
}

void AnnotationObject::setText(const QString &text)
{
    if (text == m_text)
        return;
    m_text = text;
    emit styleChanged();
    emit edited();
}

void AnnotationObject::setFontSize(int size)
{
    size = qBound(8, size, 72);
    if (size == m_fontSize)
        return;
    m_fontSize = size;
    emit styleChanged();
    emit edited();
}

void AnnotationObject::setGeometry(qreal x, qreal y, qreal width, qreal height)
{
    if (m_kind == "box") {
        width = qMax(width, kMinBoxSize);
        height = qMax(height, kMinBoxSize);
    }
    if (x == m_x && y == m_y && width == m_width && height == m_height)
        return;
    m_x = x;
    m_y = y;
    m_width = width;
    m_height = height;
    emit geometryChanged();
    emit edited();
}

void AnnotationObject::moveBy(qreal dx, qreal dy)
{
    setGeometry(m_x + dx, m_y + dy, m_width, m_height);
}

QJsonObject AnnotationObject::toJson() const
{
    QJsonObject json{{"kind", m_kind}, {"x", m_x}, {"y", m_y}, {"color", m_color}};
    if (m_kind == "box") {
        json["width"] = m_width;
        json["height"] = m_height;
    } else {
        json["text"] = m_text;
        json["fontSize"] = m_fontSize;
    }
    return json;
}

bool AnnotationObject::isValid(const QJsonObject &json)
{
    const QString kind = json["kind"].toString();
    return (kind == "box" || kind == "text") && json["x"].isDouble() && json["y"].isDouble();
}

void AnnotationObject::fromJson(const QJsonObject &json)
{
    m_x = json["x"].toDouble();
    m_y = json["y"].toDouble();
    m_width = m_kind == "box" ? qMax(json["width"].toDouble(), kMinBoxSize) : 0;
    m_height = m_kind == "box" ? qMax(json["height"].toDouble(), kMinBoxSize) : 0;
    const QString color = json["color"].toString();
    if (QColor::isValidColorName(color))
        m_color = color;
    m_text = json["text"].toString();
    m_fontSize = qBound(8, json["fontSize"].toInt(16), 72);
}
