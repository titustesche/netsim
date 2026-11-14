#include "cli/commandtree.h"

#include "core/addresses.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>

namespace sim {

namespace {

struct Token {
    QString text;
    int column = 0;
};

std::vector<Token> tokenize(const QString &line)
{
    std::vector<Token> tokens;
    int i = 0;
    while (i < line.size()) {
        while (i < line.size() && line[i].isSpace())
            ++i;
        if (i >= line.size())
            break;
        const int start = i;
        while (i < line.size() && !line[i].isSpace())
            ++i;
        tokens.push_back({line.mid(start, i - start), start});
    }
    return tokens;
}

struct Candidate {
    const CommandSpec *spec = nullptr;
    QStringList pattern;
    QStringList args;
};

bool isPlaceholder(const QString &patternToken)
{
    return patternToken.startsWith('<');
}

struct Walk {
    MatchResult::Status status = MatchResult::Ok;
    int errorColumn = 0;
    std::vector<Candidate> alive; // candidates consistent with every token walked
    int consumed = 0;             // tokens walked (after interface merging)
    bool textConsumed = false;    // a <text...> placeholder swallowed the rest
};

// Matches `tokens` position by position against all specs, IOS style: at each position
// an exact keyword beats prefixes, a prefix of several keywords is ambiguous, and
// placeholders are considered only when no keyword fits.
Walk walk(const std::vector<CommandSpec> &specs, std::vector<Token> tokens, const QString &line)
{
    Walk result;
    for (const CommandSpec &spec : specs)
        result.alive.push_back({&spec, spec.pattern.split(' ', Qt::SkipEmptyParts), {}});

    for (size_t i = 0; i < tokens.size(); ++i) {
        const Token token = tokens[i];
        const int index = int(i);

        std::vector<Candidate> keywordMatches;
        QStringList keywords;
        bool exact = false;
        for (const Candidate &c : result.alive) {
            if (c.pattern.size() <= index || isPlaceholder(c.pattern[index]))
                continue;
            if (c.pattern[index].startsWith(token.text, Qt::CaseInsensitive)) {
                keywordMatches.push_back(c);
                if (!keywords.contains(c.pattern[index]))
                    keywords << c.pattern[index];
                exact = exact || c.pattern[index].compare(token.text, Qt::CaseInsensitive) == 0;
            }
        }
        if (!keywordMatches.empty()) {
            if (exact) {
                keywordMatches.erase(std::remove_if(keywordMatches.begin(), keywordMatches.end(),
                                                    [&](const Candidate &c) {
                                                        return c.pattern[index].compare(token.text, Qt::CaseInsensitive) != 0;
                                                    }),
                                     keywordMatches.end());
            } else if (keywords.size() > 1) {
                result.status = MatchResult::Ambiguous;
                result.errorColumn = token.column;
                return result;
            }
            result.alive = keywordMatches;
            result.consumed = index + 1;
            continue;
        }

        // An interface may be typed as two words ("gig 0/0"): join them.
        const bool wantsInterface = std::any_of(result.alive.begin(), result.alive.end(), [&](const Candidate &c) {
            return c.pattern.size() > index && c.pattern[index] == "<interface>";
        });
        QString interfaceName;
        if (wantsInterface) {
            if (auto name = expandInterfaceName(token.text)) {
                interfaceName = *name;
            } else if (i + 1 < tokens.size()) {
                if (auto joined = expandInterfaceName(token.text + tokens[i + 1].text)) {
                    interfaceName = *joined;
                    tokens.erase(tokens.begin() + long(i) + 1);
                }
            }
        }

        std::vector<Candidate> placeholderMatches;
        for (Candidate c : result.alive) {
            if (c.pattern.size() <= index || !isPlaceholder(c.pattern[index]))
                continue;
            const QString &ph = c.pattern[index];
            if (ph == "<text...>") {
                c.args << line.mid(token.column).trimmed();
                result.alive = {c};
                result.consumed = int(tokens.size());
                result.textConsumed = true;
                return result;
            }
            if (ph == "<ip>" || ph == "<mask>") {
                if (!Ipv4Address::parse(token.text))
                    continue;
                c.args << token.text;
            } else if (ph == "<interface>") {
                if (interfaceName.isEmpty())
                    continue;
                c.args << interfaceName;
            } else {
                c.args << token.text;
            }
            placeholderMatches.push_back(c);
        }
        if (placeholderMatches.empty()) {
            result.status = MatchResult::Invalid;
            result.errorColumn = token.column;
            return result;
        }
        result.alive = placeholderMatches;
        result.consumed = index + 1;
    }
    result.consumed = int(tokens.size());
    return result;
}

QString keywordHelp(const QString &keyword)
{
    static const QHash<QString, QString> table = {
        {"show", "Show running system information"},
        {"ip", "IP information and configuration"},
        {"no", "Negate a command or set its defaults"},
        {"clear", "Reset functions"},
        {"mac", "MAC configuration"},
        {"configure", "Enter configuration mode"},
        {"route", "Routing table"},
        {"address", "Set the IP address of an interface"},
        {"do", "Run an EXEC command from configuration mode"},
    };
    return table.value(keyword);
}

QString displayName(const QString &patternToken)
{
    if (patternToken == "<ip>" || patternToken == "<mask>")
        return "A.B.C.D";
    if (patternToken == "<word>")
        return "WORD";
    if (patternToken == "<text...>")
        return "LINE";
    return patternToken;
}

} // namespace

std::optional<QString> expandInterfaceName(const QString &typed)
{
    // Type, then a port number (up to three parts), optionally ".<subinterface>".
    static const QRegularExpression re("^([A-Za-z]+)\\s*(\\d+(?:/\\d+){0,2})(\\.\\d+)?$");
    const QRegularExpressionMatch m = re.match(typed.trimmed());
    if (!m.hasMatch())
        return std::nullopt;
    const QString type = m.captured(1);
    // "vlan 10": a VLAN interface has a plain number and no subinterfaces.
    if (QString("Vlan").startsWith(type, Qt::CaseInsensitive) && type.size() >= 2) {
        if (m.captured(2).contains('/') || !m.captured(3).isEmpty())
            return std::nullopt;
        return "Vlan" + m.captured(2);
    }
    for (const QString &full : {QString("GigabitEthernet"), QString("FastEthernet"), QString("Serial")}) {
        if (full.startsWith(type, Qt::CaseInsensitive))
            return full + m.captured(2) + m.captured(3);
    }
    return std::nullopt;
}

MatchResult matchCommand(const std::vector<CommandSpec> &specs, const QString &line)
{
    const std::vector<Token> tokens = tokenize(line);
    MatchResult result;
    if (tokens.empty()) {
        result.status = MatchResult::Incomplete;
        return result;
    }
    const Walk w = walk(specs, tokens, line);
    result.status = w.status;
    result.errorColumn = w.errorColumn;
    if (w.status != MatchResult::Ok)
        return result;
    for (const Candidate &c : w.alive) {
        if (c.pattern.size() == w.consumed || w.textConsumed) {
            result.spec = c.spec;
            result.args = c.args;
            return result;
        }
    }
    result.status = MatchResult::Incomplete;
    return result;
}

QStringList helpFor(const std::vector<CommandSpec> &specs, const QString &text)
{
    std::vector<Token> tokens = tokenize(text);
    const bool listNext = tokens.empty() || text.back().isSpace();
    QString partial;
    if (!listNext) {
        partial = tokens.back().text;
        tokens.pop_back();
    }
    const Walk w = walk(specs, tokens, text);
    if (w.status != MatchResult::Ok || w.textConsumed)
        return {"% Unrecognized command"};

    QStringList names;
    QHash<QString, QString> help;
    bool carriageReturn = false;
    for (const Candidate &c : w.alive) {
        if (c.pattern.size() == w.consumed) {
            carriageReturn = carriageReturn || listNext;
            continue;
        }
        const QString &next = c.pattern[w.consumed];
        if (!listNext && (isPlaceholder(next) || !next.startsWith(partial, Qt::CaseInsensitive)))
            continue;
        const QString name = displayName(next);
        if (names.contains(name))
            continue;
        names << name;
        const bool last = c.pattern.size() == w.consumed + 1;
        QString description = (last || isPlaceholder(next)) ? c.spec->help : keywordHelp(next);
        if (description.isEmpty())
            description = c.spec->help;
        help[name] = description;
    }
    if (names.isEmpty() && !carriageReturn)
        return {"% Unrecognized command"};
    names.sort(Qt::CaseInsensitive);
    QStringList lines;
    for (const QString &name : names)
        lines << QString("  %1 %2").arg(name, -16).arg(help[name]);
    if (carriageReturn)
        lines << "  <cr>";
    return lines;
}

QString completeLine(const std::vector<CommandSpec> &specs, const QString &line)
{
    std::vector<Token> tokens = tokenize(line);
    if (tokens.empty() || line.back().isSpace())
        return line;
    const Token last = tokens.back();
    tokens.pop_back();
    const Walk w = walk(specs, tokens, line);
    if (w.status != MatchResult::Ok || w.textConsumed)
        return line;
    QStringList keywords;
    for (const Candidate &c : w.alive) {
        if (c.pattern.size() <= w.consumed)
            continue;
        const QString &next = c.pattern[w.consumed];
        if (!isPlaceholder(next) && next.startsWith(last.text, Qt::CaseInsensitive) && !keywords.contains(next))
            keywords << next;
    }
    if (keywords.size() != 1)
        return line;
    return line.left(last.column) + keywords.first() + " ";
}

} // namespace sim
