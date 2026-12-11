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
