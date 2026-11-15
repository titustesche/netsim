#include "core/ptxml.h"

#include "core/pktfile.h"

#include <QHash>
#include <QXmlStreamReader>
#include <algorithm>
#include <unordered_map>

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

// Escapes what XML requires, plus what a parser would otherwise change: a carriage return
// (read as a line feed), "]]>" in text (not allowed raw), and line breaks and tabs in
// attributes (read as spaces).
void escape(QByteArray &out, const QString &text, bool attribute)
{
    QString escaped;
    escaped.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar ch = text[i];
        if (ch == '&')
            escaped += "&amp;";
        else if (ch == '<')
            escaped += "&lt;";
        else if (ch == '\r')
            escaped += "&#13;";
        else if (attribute && ch == '"')
            escaped += "&quot;";
        else if (attribute && ch == '\n')
            escaped += "&#10;";
        else if (attribute && ch == '\t')
            escaped += "&#9;";
        else if (!attribute && ch == '>' && i >= 2 && text[i - 1] == ']' && text[i - 2] == ']')
            escaped += "&gt;";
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

QString quoted(const QString &value)
{
    return '"' + value + '"';
}

// Content hashes let identical subtrees be skipped without walking them again.
struct Hashes {
    std::unordered_map<const Element *, size_t> byElement;

    size_t of(const Element &e)
    {
        auto it = byElement.find(&e);
        if (it != byElement.end())
            return it->second;
        size_t h = qHash(e.name) ^ (qHash(e.text) * 31);
        for (const auto &attr : e.attributes)
            h = h * 1000003 + qHash(attr.first) * 17 + qHash(attr.second);
        for (const auto &c : e.children)
            h = h * 1000003 + of(*c);
        byElement[&e] = h;
        return h;
    }
};

bool sameContent(const Element &a, const Element &b)
{
    if (a.name != b.name || a.text != b.text || a.attributes != b.attributes || a.children.size() != b.children.size())
        return false;
    for (size_t i = 0; i < a.children.size(); ++i) {
        if (!sameContent(*a.children[i], *b.children[i]))
            return false;
    }
    return true;
}

bool equalElements(const Element &a, const Element &b, Hashes &hashes)
{
    return hashes.of(a) == hashes.of(b) && sameContent(a, b);
}

// Aligns two lists of same-named siblings: longest common subsequence by content, then
// the leftovers between two anchors are paired in order (those are the changed ones).
// Returns for every element of `as` the index of its partner in `bs`, or -1.
std::vector<int> alignSiblings(const std::vector<const Element *> &as, const std::vector<const Element *> &bs,
                               Hashes &hashes)
{
    const int n = int(as.size());
    const int m = int(bs.size());
    std::vector<int> partner(n, -1);
    int head = 0;
    while (head < n && head < m && equalElements(*as[head], *bs[head], hashes)) {
        partner[head] = head;
        ++head;
    }
    int tail = 0;
    while (tail < n - head && tail < m - head && equalElements(*as[n - 1 - tail], *bs[m - 1 - tail], hashes)) {
        partner[n - 1 - tail] = m - 1 - tail;
        ++tail;
    }
    const int rn = n - head - tail;
    const int rm = m - head - tail;
    std::vector<int> anchor; // partner for the middle part, in a-relative indices
    anchor.assign(rn, -1);
    // Above this many cells the table would cost too much memory; the middle is then paired in
    // order (a coarser but still correct report).
    constexpr qint64 kMaxLcsCells = 16 * 1000 * 1000;
    if (rn > 0 && rm > 0 && qint64(rn) * rm <= kMaxLcsCells) {
        // lcs[i][j]: length of the LCS of the middle parts starting at i and j.
        std::vector<std::vector<int>> lcs(rn + 1, std::vector<int>(rm + 1, 0));
        for (int i = rn - 1; i >= 0; --i) {
            for (int j = rm - 1; j >= 0; --j) {
                lcs[i][j] = equalElements(*as[head + i], *bs[head + j], hashes) ? lcs[i + 1][j + 1] + 1
                                                                                  : std::max(lcs[i + 1][j], lcs[i][j + 1]);
            }
        }
        int i = 0;
        int j = 0;
        while (i < rn && j < rm) {
            if (equalElements(*as[head + i], *bs[head + j], hashes) && lcs[i][j] == lcs[i + 1][j + 1] + 1) {
                anchor[i] = j;
                ++i;
                ++j;
            } else if (lcs[i + 1][j] >= lcs[i][j + 1]) {
                ++i;
            } else {
                ++j;
            }
        }
    }
    // Pair the unanchored elements of each gap in order.
    int i = 0;
    int j = 0;
    while (i < rn || j < rm) {
        if (i < rn && anchor[i] >= 0) {
            partner[head + i] = head + anchor[i];
            j = anchor[i] + 1;
            ++i;
            continue;
        }
        const int gapStartA = i;
        while (i < rn && anchor[i] < 0)
            ++i;
        const int gapEndB = i < rn ? anchor[i] : rm;
        int pairs = std::min(i - gapStartA, gapEndB - j);
        for (int k = 0; k < pairs; ++k)
            partner[head + gapStartA + k] = head + j + k;
        j = gapEndB;
        if (i >= rn && j >= rm)
            break;
    }
    return partner;
}

void diffInto(const Element &a, const Element &b, QStringList &lines, Hashes &hashes)
{
    if (equalElements(a, b, hashes))
        return;
    const QString where = a.path();
    for (const auto &attr : a.attributes) {
        bool found = false;
        for (const auto &other : b.attributes) {
            if (other.first != attr.first)
                continue;
            found = true;
            if (other.second != attr.second)
                lines << QString("%1: attribute %2 %3 → %4").arg(where, attr.first, quoted(attr.second), quoted(other.second));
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
        lines << QString("%1: text %2 → %3").arg(where, quoted(a.text), quoted(b.text));

    // Children are grouped by name once, then each group is aligned on its own.
    QHash<QString, std::vector<int>> aByName;
    QHash<QString, std::vector<int>> bByName;
    for (size_t i = 0; i < a.children.size(); ++i)
        aByName[a.children[i]->name].push_back(int(i));
    for (size_t i = 0; i < b.children.size(); ++i)
        bByName[b.children[i]->name].push_back(int(i));

    std::vector<int> matchOfA(a.children.size(), -1);
    std::vector<bool> usedB(b.children.size(), false);
    for (auto it = aByName.cbegin(); it != aByName.cend(); ++it) {
        std::vector<const Element *> as;
        for (const int index : it.value())
            as.push_back(a.children[index].get());
        std::vector<const Element *> bs;
        std::vector<int> bIndexes = bByName.value(it.key());
        for (const int index : bIndexes)
            bs.push_back(b.children[index].get());
        const std::vector<int> partner = alignSiblings(as, bs, hashes);
        for (size_t k = 0; k < partner.size(); ++k) {
            if (partner[k] >= 0) {
                matchOfA[it.value()[k]] = bIndexes[partner[k]];
                usedB[bIndexes[partner[k]]] = true;
            }
        }
    }

    int lastB = -1;
    bool reordered = false;
    for (size_t i = 0; i < a.children.size(); ++i) {
        if (matchOfA[i] < 0) {
            lines << QString("%1: removed").arg(a.children[i]->path());
            continue;
        }
        if (matchOfA[i] < lastB)
            reordered = true;
        lastB = std::max(lastB, matchOfA[i]);
        diffInto(*a.children[i], *b.children[matchOfA[i]], lines, hashes);
    }
    if (reordered)
        lines << QString("%1: order of children changed").arg(where);
    for (size_t i = 0; i < b.children.size(); ++i) {
        if (!usedB[i])
            lines << QString("%1: added %2").arg(where, b.children[i]->name);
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
    Hashes hashes;
    diffInto(a, b, lines, hashes);
    return lines;
}

QString diffPktFiles(const QByteArray &a, const QByteArray &b, QString *error)
{
    QByteArray xml[2];
    const QByteArray *inputs[2] = {&a, &b};
    std::unique_ptr<Element> roots[2];
    for (int i = 0; i < 2; ++i) {
        // Raw XML starts with '<'; anything else is a container.
        if (inputs[i]->trimmed().startsWith('<')) {
            xml[i] = *inputs[i];
        } else {
            const Result decoded = decodePktFile(*inputs[i], &xml[i]);
            if (!decoded.ok) {
                if (error)
                    *error = QString("%1: %2").arg(i == 0 ? "first file" : "second file", decoded.error);
                return {};
            }
        }
        QString parseError;
        roots[i] = parse(xml[i], &parseError);
        if (!roots[i]) {
            if (error)
                *error = QString("%1: %2").arg(i == 0 ? "first file" : "second file", parseError);
            return {};
        }
    }
    return diff(*roots[0], *roots[1]).join('\n');
}

} // namespace sim::ptxml
