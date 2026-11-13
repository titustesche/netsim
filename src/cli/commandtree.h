#pragma once

#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
#include <vector>

namespace sim {

// One command of an IOS-style mode. `pattern` is a space separated list of literal
// keywords and placeholders: <ip> <mask> <word> <interface> <text...>.
// Keywords may be abbreviated to any unique prefix.
struct CommandSpec {
    QString pattern;
    QString help;
    std::function<void(const QStringList &args)> run; // args = placeholder values in order
};

struct MatchResult {
    enum Status { Ok, Invalid, Ambiguous, Incomplete };
    Status status = Invalid;
    int errorColumn = 0; // column in the input line of the first unacceptable token
    const CommandSpec *spec = nullptr;
    QStringList args;
};

MatchResult matchCommand(const std::vector<CommandSpec> &specs, const QString &line);

// Context help for "?": `text` is the input before the question mark. A trailing space
// (or empty text) lists what may come next; otherwise the keywords completing the last word.
QStringList helpFor(const std::vector<CommandSpec> &specs, const QString &text);

// Tab completion of the last word when it is an unambiguous keyword prefix.
QString completeLine(const std::vector<CommandSpec> &specs, const QString &line);

// "g0/0", "gi0/0", "gig 0/0" -> "GigabitEthernet0/0"; "fa0/1" -> "FastEthernet0/1";
// "s0/1/0" -> "Serial0/1/0".
std::optional<QString> expandInterfaceName(const QString &typed);

} // namespace sim
