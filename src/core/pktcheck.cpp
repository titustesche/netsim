#include "core/pktcheck.h"

#include <QFile>
#include <QRegularExpression>

namespace sim {

using ptxml::Element;

namespace {

// UNVERIFIED (design §1.3): Packet Tracer's fresh look-and-feel values are not in any file; confirmed at stop 1.
struct FreshOption {
    const char *name;
    const char *value;
};
const FreshOption kFreshOptions[] = {
    {"APP_WIN_MAX", "false"},   {"APP_WIN_WIDTH", "1024"},  {"APP_WIN_HEIGHT", "768"},
    {"DIALOG_MAX", "false"},    {"DIALOG_WIDTH", "700"},    {"DIALOG_HEIGHT", "680"},
    {"COLORSCHEME", ""},        {"ANSWER_TREE_SELECTED", "0"}, {"ANSWER_TREE_CHECK_BOX", ""},
};

// Shapes of personal paths. Script escapes such as \s, \\/g or "\\s" are not paths: a UNC path needs
// two backslashes, a host name, a backslash and a share name.
struct PathShape {
    QRegularExpression re;
    const char *what;
};
const std::vector<PathShape> &pathShapes()
{
    static const std::vector<PathShape> shapes = {
        {QRegularExpression(R"((?<![A-Za-z])[A-Za-z]:[\\/][\w.~$-])"), "a drive-letter path"},
        {QRegularExpression(R"(\\\\[\w.-]+\\[\w$.-]+)"), "a network (UNC) path"},
        {QRegularExpression(R"((?<![\w.])/Users/[\w.-])"), "a /Users path"},
        {QRegularExpression(R"((?<![\w.])/home/[\w.-])"), "a /home path"},
        {QRegularExpression(R"((?<!\w)~/[\w.-])"), "a ~/ path"},
    };
    return shapes;
}

// Why `value` is not allowed in a shipped file, or an empty string.
QString valueProblem(const QString &value, const QStringList &privateStrings)
{
    if (value.isEmpty())
        return {};
    for (const auto &shape : pathShapes())
        if (shape.re.match(value).hasMatch())
            return QString("contains %1").arg(shape.what);
    for (const QString &secret : privateStrings)
        if (!secret.isEmpty() && value.contains(secret, Qt::CaseInsensitive))
            return "contains a private string";
    return {};
}

void scan(const Element &e, const QStringList &privateStrings, QStringList &out)
{
    if (const QString why = valueProblem(e.text, privateStrings); !why.isEmpty())
        out << e.path() + ": text " + why;
    for (const auto &[attr, value] : e.attributes)
        if (const QString why = valueProblem(value, privateStrings); !why.isEmpty())
            out << e.path() + ": attribute " + attr + " " + why;
    for (const auto &c : e.children)
        scan(*c, privateStrings, out);
}

void notesProblems(const Element &e, QStringList &out)
{
    if (e.name == "NOTES" && !e.text.trimmed().isEmpty())
        out << e.path() + ": has notes";
    for (const auto &c : e.children)
        notesProblems(*c, out);
}

void clearNotes(Element &e)
{
    if (e.name == "NOTES")
        e.text.clear();
    for (const auto &c : e.children)
        clearNotes(*c);
}

void removeChildren(Element &e)
{
    while (!e.children.empty())
        e.remove(e.children.back().get());
}

} // namespace

QStringList ptPrivacyProblems(const Element &root, const QStringList &privateStrings)
{
    QStringList out;
    if (const Element *options = root.child(u"OPTIONS")) {
        if (const Element *recent = options->child(u"RECENT_FILES"); recent && !recent->children.empty())
            out << recent->path() + ": lists recently opened files";
        if (const Element *logon = options->child(u"LAST_LOGON_TIME")) {
            const QString t = logon->text.trimmed();
            if (!t.isEmpty() && t != "0")
                out << logon->path() + ": has a last-logon time";
        }
        if (const Element *server = options->child(u"LAST_LOGIN_SERVER"); server && !server->text.trimmed().isEmpty())
            out << server->path() + ": has a last-login server";
    }
    if (const Element *logs = root.child(u"COMMAND_LOGS"); logs && !logs->children.empty())
        out << logs->path() + ": has command logs";
    if (const Element *network = root.child(u"NETWORK"))
        if (const Element *description = network->child(u"DESCRIPTION"); description && !description->text.trimmed().isEmpty())
            out << description->path() + ": has a network description";
    if (const Element *workspace = root.child(u"PHYSICALWORKSPACE"))
        notesProblems(*workspace, out);
    if (const Element *profile = root.child(u"USER_PROFILE")) {
        const Element *name = profile->child(u"NAME");
        if (name && name->text.trimmed() != "Guest")
            out << name->path() + ": is not Guest";
        for (const auto *field : {u"EMAIL", u"ADDITIONAL_INFO"})
            if (const Element *c = profile->child(field); c && !c->text.trimmed().isEmpty())
                out << c->path() + ": is not empty";
    }
    scan(root, privateStrings, out);
    return out;
}

QStringList ptPrivateStrings()
{
    const QString path = qEnvironmentVariable("NETSIM_PRIVATE_STRINGS");
    if (path.isEmpty())
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QStringList out;
    for (const QString &raw : QString::fromUtf8(file.readAll()).split('\n')) {
        const QString line = raw.trimmed();
        if (!line.isEmpty() && !line.startsWith('#'))
            out << line;
    }
    return out;
}

void ptStripPersonalData(Element &root)
{
    if (Element *options = root.child(u"OPTIONS")) {
        if (Element *recent = options->child(u"RECENT_FILES"))
            removeChildren(*recent);
        if (Element *logon = options->child(u"LAST_LOGON_TIME"))
            logon->text = "0";
        if (Element *server = options->child(u"LAST_LOGIN_SERVER"))
            server->text.clear();
        for (const auto &option : kFreshOptions)
            if (Element *c = options->child(QString::fromLatin1(option.name)))
                c->text = QString::fromLatin1(option.value);
    }
    if (Element *logs = root.child(u"COMMAND_LOGS"))
        removeChildren(*logs);
    if (Element *workspace = root.child(u"PHYSICALWORKSPACE"))
        clearNotes(*workspace);
    if (Element *network = root.child(u"NETWORK"))
        if (Element *description = network->child(u"DESCRIPTION"))
            description->text.clear();
    if (Element *profile = root.child(u"USER_PROFILE")) {
        if (Element *name = profile->child(u"NAME"))
            name->text = "Guest";
        if (Element *email = profile->child(u"EMAIL"))
            email->text.clear();
        if (Element *info = profile->child(u"ADDITIONAL_INFO"))
            info->text.clear();
    }
}

} // namespace sim
