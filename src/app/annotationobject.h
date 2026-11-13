#pragma once

#include <QJsonObject>
#include <QObject>

// A drawing on the canvas that is not part of the network: a coloured box or a text
// note. Annotations are saved with the file and always sit behind devices and cables.
class AnnotationObject : public QObject {
    Q_OBJECT
    Q_PROPERTY(int annotationId READ annotationId CONSTANT)
    Q_PROPERTY(QString kind READ kind CONSTANT) // "box" | "text"
    Q_PROPERTY(qreal x READ x NOTIFY geometryChanged)
    Q_PROPERTY(qreal y READ y NOTIFY geometryChanged)
    Q_PROPERTY(qreal width READ width NOTIFY geometryChanged)
    Q_PROPERTY(qreal height READ height NOTIFY geometryChanged)
    Q_PROPERTY(QString color READ color WRITE setColor NOTIFY styleChanged)
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY styleChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY styleChanged)

public:
    static constexpr qreal kMinBoxSize = 24;

    AnnotationObject(int id, const QString &kind, QObject *parent = nullptr);

    int annotationId() const { return m_id; }
    QString kind() const { return m_kind; }
    qreal x() const { return m_x; }
    qreal y() const { return m_y; }
    qreal width() const { return m_width; }
    qreal height() const { return m_height; }
    QString color() const { return m_color; }
    QString text() const { return m_text; }
    int fontSize() const { return m_fontSize; }

    void setColor(const QString &color);
    void setText(const QString &text);
    void setFontSize(int size);
    // Top-left corner and size in canvas coordinates; boxes have a minimum size.
    Q_INVOKABLE void setGeometry(qreal x, qreal y, qreal width, qreal height);
    Q_INVOKABLE void moveBy(qreal dx, qreal dy);

    QJsonObject toJson() const;
    // Returns false if the object does not describe an annotation.
    static bool isValid(const QJsonObject &json);
    void fromJson(const QJsonObject &json);

signals:
    void geometryChanged();
    void styleChanged();
    void edited(); // anything changed: the document is dirty

private:
    int m_id;
    QString m_kind;
    qreal m_x = 0, m_y = 0, m_width = 0, m_height = 0;
    QString m_color = "#3b82f6";
    QString m_text;
    int m_fontSize = 16;
};
