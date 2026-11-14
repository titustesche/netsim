#include "core/ptxml.h"

#include <QHash>
#include <QXmlStreamReader>

namespace sim::ptxml {

Element *Element::child(QStringView childName) const
{
    for (const auto &c : children) {
        if (c->name == childName)
            return c.get();
    }
    return nullptr;
}

std::vector<Element *> Element::all(QStringView childName) const
{
    std::vector<Element *> result;
    for (const auto &c : children) {
        if (c->name == childName)
            result.push_back(c.get());
    }
    return result;
}

QString Element::textOf(QStringView childName) const
{
    const Element *c = child(childName);
    return c ? c->text.trimmed() : QString();
}

Element *Element::find(QStringView descendant) const
{
    for (const auto &c : children) {
        if (c->name == descendant)
            return c.get();
        if (Element *deeper = c->find(descendant))
            return deeper;
    }
    return nullptr;
}

QString Element::attribute(QStringView attributeName) const
{
    for (const auto &a : attributes) {
        if (a.first == attributeName)
            return a.second;
    }
    return {};
}

void Element::setAttribute(const QString &attributeName, const QString &value)
{
    for (auto &a : attributes) {
        if (a.first == attributeName) {
            a.second = value;
            return;
        }
    }
    attributes.append({attributeName, value});
}

Element &Element::append(const QString &childName, const QString &childText)
{
    auto created = std::make_unique<Element>();
    created->name = childName;
    created->text = childText;
    created->parent = this;
    children.push_back(std::move(created));
    return *children.back();
}

Element &Element::insert(int index, std::unique_ptr<Element> newChild)
{
    newChild->parent = this;
    index = qBound(0, index, int(children.size()));
    return **children.insert(children.begin() + index, std::move(newChild));
}

int Element::indexOf(const Element *existing) const
{
    for (size_t i = 0; i < children.size(); ++i) {
        if (children[i].get() == existing)
            return int(i);
    }
    return -1;
}

void Element::remove(Element *existing)
{
    const int index = indexOf(existing);
    if (index >= 0)
        children.erase(children.begin() + index);
}

void Element::setChildText(const QString &childName, const QString &childText)
{
    if (Element *existing = child(childName))
        existing->text = childText;
    else
        append(childName, childText);
}

std::unique_ptr<Element> Element::clone() const
{
    auto copy = std::make_unique<Element>();
    copy->name = name;
    copy->attributes = attributes;
    copy->text = text;
    for (const auto &c : children) {
        copy->children.push_back(c->clone());
        copy->children.back()->parent = copy.get();
    }
    return copy;
}

QString Element::path() const
{
    if (!parent)
        return name;
    int same = 0;
    int position = 0;
    for (const auto &c : parent->children) {
        if (c.get() == this)
            position = same;
        if (c->name == name)
            ++same;
    }
    QString result = parent->path() + '/' + name;
    if (same > 1)
        result += QString("[%1]").arg(position);
    return result;
}

namespace {

// Control characters are not allowed in XML but Packet Tracer writes them (a `banner motd ^C`
// holds a 0x03). They pass through the reader as private-use characters.
constexpr char16_t kEscapeBase = 0xE000;

bool isControl(unsigned char byte)
{
    return (byte >= 0x01 && byte <= 0x08) || byte == 0x0B || byte == 0x0C || (byte >= 0x0E && byte <= 0x1F);
}

QByteArray hideControls(const QByteArray &xml)
{
    QByteArray result;
    result.reserve(xml.size());
    for (const char c : xml) {
        const auto byte = static_cast<unsigned char>(c);
        if (isControl(byte)) {
            const char16_t mapped = kEscapeBase + byte;
            result += QString(QChar(mapped)).toUtf8();
        } else {
            result += c;
        }
    }
    return result;
}

QString restoreControls(QString text)
{
    for (QChar &ch : text) {
        const char16_t unit = ch.unicode();
        if (unit > kEscapeBase && unit <= kEscapeBase + 0x1F && isControl(static_cast<unsigned char>(unit - kEscapeBase)))
            ch = QChar(unit - kEscapeBase);
    }
    return text;
}

void escape(QByteArray &out, const QString &text, bool attribute)
{
    QString escaped;
    escaped.reserve(text.size());
    for (const QChar ch : text) {
        if (ch == '&')
            escaped += "&amp;";
        else if (ch == '<')
            escaped += "&lt;";
        else if (attribute && ch == '"')
            escaped += "&quot;";
        else
            escaped += ch;
    }
    out += escaped.toUtf8();
}

void writeElement(QByteArray &out, const Element &e, int depth)
{
    out += QByteArray(depth, ' ');
    out += '<' + e.name.toUtf8();
    for (const auto &a : e.attributes) {
        out += ' ' + a.first.toUtf8() + "=\"";
        escape(out, a.second, true);
        out += '"';
    }
    if (e.children.empty() && e.text.isEmpty()) {
        out += "/>\n";
        return;
    }
    out += '>';
    if (e.children.empty()) {
        escape(out, e.text, false);
    } else {
        out += '\n';
        for (const auto &c : e.children)
            writeElement(out, *c, depth + 1);
        out += QByteArray(depth, ' ');
    }
    out += "</" + e.name.toUtf8() + ">\n";
}

void diffInto(const Element &a, const Element &b, QStringList &lines)
{
    const QString where = a.path();
    for (const auto &attr : a.attributes) {
        bool found = false;
        for (const auto &other : b.attributes) {
            if (other.first != attr.first)
                continue;
            found = true;
            if (other.second != attr.second)
                lines << QString("%1: attribute %2 %3 → %4").arg(where, attr.first, attr.second, other.second);
        }
        if (!found)
            lines << QString("%1: attribute %2 removed").arg(where, attr.first);
    }
    for (const auto &other : b.attributes) {
        bool inA = false;
        for (const auto &attr : a.attributes)
            inA = inA || attr.first == other.first;
        if (!inA)
            lines << QString("%1: attribute %2 added").arg(where, other.first);
    }
    if (a.text != b.text)
        lines << QString("%1: text %2 → %3").arg(where, a.text, b.text);

    // Children are matched by name and occurrence number.
    QHash<QString, int> seen;
    for (const auto &c : a.children) {
        const int n = seen[c->name]++;
        const Element *match = nullptr;
        int count = 0;
        for (const auto &o : b.children) {
            if (o->name == c->name && count++ == n) {
                match = o.get();
                break;
            }
        }
        if (match)
            diffInto(*c, *match, lines);
        else
            lines << QString("%1: removed").arg(c->path());
    }
    seen.clear();
    for (const auto &o : b.children) {
        const int n = seen[o->name]++;
        int count = 0;
        bool inA = false;
        for (const auto &c : a.children) {
            if (c->name == o->name && count++ == n) {
                inA = true;
                break;
            }
        }
        if (!inA)
            lines << QString("%1: added %2").arg(where, o->name);
    }
}

} // namespace

std::unique_ptr<Element> parse(const QByteArray &xml, QString *error)
{
    QXmlStreamReader reader(hideControls(xml));
    std::unique_ptr<Element> root;
    Element *current = nullptr;
    while (!reader.atEnd()) {
        switch (reader.readNext()) {
        case QXmlStreamReader::StartElement: {
            auto element = std::make_unique<Element>();
            element->name = reader.name().toString();
            for (const QXmlStreamAttribute &a : reader.attributes())
                element->attributes.append({a.name().toString(), restoreControls(a.value().toString())});
            Element *raw = element.get();
            if (current) {
                element->parent = current;
                current->children.push_back(std::move(element));
            } else if (!root) {
                root = std::move(element);
            }
            current = raw;
            break;
        }
        case QXmlStreamReader::EndElement:
            if (current) {
                if (!current->children.empty())
                    current->text.clear(); // whitespace between elements is formatting
                else
                    current->text = restoreControls(current->text);
                current = current->parent;
            }
            break;
        case QXmlStreamReader::Characters:
            if (current && current->children.empty())
                current->text += reader.text();
            break;
        default:
            break;
        }
    }
    if (reader.hasError()) {
        if (error)
            *error = reader.errorString();
        return nullptr;
    }
    if (!root) {
        if (error)
            *error = "The document is empty";
        return nullptr;
    }
    return root;
}

QByteArray write(const Element &root)
{
    QByteArray out;
    writeElement(out, root, 0);
    return out;
}

QStringList diff(const Element &a, const Element &b)
{
    QStringList lines;
    if (a.name != b.name)
        lines << QString("%1: name %2 → %3").arg(a.path(), a.name, b.name);
    diffInto(a, b, lines);
    return lines;
}

} // namespace sim::ptxml
