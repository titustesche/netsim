#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <memory>
#include <vector>

namespace sim::ptxml {

// A mutable XML tree for Packet Tracer documents (QtCore has a stream reader but no DOM).
// It keeps what a Packet Tracer file needs to survive an edit: attribute order, the exact
// text of every leaf and control characters inside text.
struct Element {
    QString name;
    QList<QPair<QString, QString>> attributes;
    QString text; // exact text of a leaf; empty for elements with children
    std::vector<std::unique_ptr<Element>> children;
    Element *parent = nullptr;

    Element *child(QStringView childName) const;
    std::vector<Element *> all(QStringView childName) const;
    QString textOf(QStringView childName) const; // trimmed text of the first such child
    Element *find(QStringView descendant) const; // first descendant, depth first

    QString attribute(QStringView attributeName) const;
    void setAttribute(const QString &attributeName, const QString &value);

    Element &append(const QString &childName, const QString &childText = {});
    Element &insert(int index, std::unique_ptr<Element> newChild);
    int indexOf(const Element *existing) const;
    void remove(Element *existing);
    void setChildText(const QString &childName, const QString &childText); // appends the child if missing

    std::unique_ptr<Element> clone() const;
    // e.g. PACKETTRACER5/NETWORK/DEVICES/DEVICE[3]/ENGINE/NAME; the index (zero based, among
    // siblings of the same name) is given where the name is not unique.
    QString path() const;
};

// The root element, or null with `error` set.
std::unique_ptr<Element> parse(const QByteArray &xml, QString *error);
// Packet Tracer style: no declaration, one space of indent per level, `<X/>` when empty.
QByteArray write(const Element &root);
// One line per difference: "<path>: <what>". Same-named siblings are aligned by content, so an
// inserted or removed element is one line; values are quoted so spaces show.
QStringList diff(const Element &a, const Element &b);
// Decodes each side (a .pkt container, or raw XML) and returns the diff lines joined by '\n'.
// On a parse failure returns an empty string with `error` set.
QString diffPktFiles(const QByteArray &a, const QByteArray &b, QString *error);

} // namespace sim::ptxml
