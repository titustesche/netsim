#include "core/pktcheck.h"

#include "core/pktports.h"

#include <QFile>
#include <QHash>
#include <QSet>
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

// ---- consistency check ----

QStringList uuidChain(const QString &path)
{
    QStringList out;
    for (const QString &part : path.split(','))
        if (!part.trimmed().isEmpty())
            out << part.trimmed();
    return out;
}

// The NODE with that UUID_STR directly below `parent` (the workspace, or a NODE through CHILDREN).
const Element *childNode(const Element &parent, const QString &uuid)
{
    const Element *list = parent.name == u"NODE" ? parent.child(u"CHILDREN") : &parent;
    if (!list)
        return nullptr;
    for (const Element *node : list->all(u"NODE"))
        if (node->textOf(u"UUID_STR") == uuid)
            return node;
    return nullptr;
}

// The NODE a chain of uuids ends at, walking the location tree from the top; null if any step is missing.
const Element *nodeAtChain(const Element *workspace, const QStringList &chain)
{
    if (!workspace || chain.isEmpty())
        return nullptr;
    const Element *node = workspace;
    for (const QString &uuid : chain) {
        node = childNode(*node, uuid);
        if (!node)
            return nullptr;
    }
    return node;
}

struct DeviceInfo {
    const Element *device = nullptr;
    const Element *engine = nullptr;
    QString name; // ENGINE/NAME
    QString ref;  // ENGINE/SAVE_REF_ID
};

class ConsistencyCheck {
public:
    ConsistencyCheck(const Element &root, QStringList &out) : m_root(root), m_out(out) {}

    void run()
    {
        collectDevices();
        duplicates();
        for (const DeviceInfo &info : m_devices)
            deviceProblems(info);
        cables();
        homeRack();
        geographicView();
        externalPorts();
    }

private:
    const Element &m_root;
    QStringList &m_out;
    std::vector<DeviceInfo> m_devices;
    QHash<QString, int> m_refCount;
    QHash<QString, const DeviceInfo *> m_byRef; // null when two devices share the reference
    QSet<QString> m_names;
    QHash<const Element *, std::vector<PtPortRef>> m_ports;

    const Element *workspace() const { return m_root.child(u"PHYSICALWORKSPACE"); }

    static QString addressOf(const DeviceInfo &info)
    {
        const Element *workspace = info.device->child(u"WORKSPACE");
        const Element *logical = workspace ? workspace->child(u"LOGICAL") : nullptr;
        return logical ? logical->textOf(u"DEV_ADDR") : QString();
    }

    void collectDevices()
    {
        const Element *network = m_root.child(u"NETWORK");
        const Element *devices = network ? network->child(u"DEVICES") : nullptr;
        if (!devices)
            return;
        for (const Element *device : devices->all(u"DEVICE")) {
            const Element *engine = device->child(u"ENGINE");
            if (!engine)
                continue;
            m_devices.push_back({device, engine, engine->textOf(u"NAME"), engine->textOf(u"SAVE_REF_ID")});
        }
        for (const DeviceInfo &info : m_devices) {
            m_names.insert(info.name);
            if (!info.ref.isEmpty() && ++m_refCount[info.ref] == 1)
                m_byRef.insert(info.ref, &info);
        }
        for (auto it = m_refCount.constBegin(); it != m_refCount.constEnd(); ++it)
            if (it.value() > 1)
                m_byRef[it.key()] = nullptr;
    }

    void duplicates()
    {
        QSet<QString> reported;
        for (const DeviceInfo &info : m_devices)
            if (m_refCount.value(info.ref) > 1 && !reported.contains(info.ref)) {
                reported.insert(info.ref);
                m_out << QString("two devices share the reference %1").arg(info.ref);
            }
        QHash<QString, int> addresses;
        for (const DeviceInfo &info : m_devices)
            if (const QString address = addressOf(info); !address.isEmpty() && ++addresses[address] == 2)
                m_out << QString("two devices share the memory address %1").arg(address);
    }

    void deviceProblems(const DeviceInfo &info)
    {
        const Element *workspaceElement = info.device->child(u"WORKSPACE");
        if (workspaceElement) {
            const QString physical = workspaceElement->textOf(u"PHYSICAL");
            if (!physical.isEmpty())
                physicalPlace(info, *workspaceElement, physical);
            if (const Element *logical = workspaceElement->child(u"LOGICAL")) {
                const QString cluster = logical->textOf(u"DEVCLUSTERID");
                if (!cluster.isEmpty() && !clusterIds().contains(cluster))
                    m_out << QString("%1 is in a cluster that does not exist").arg(info.name);
            }
        }
        licenseSerial(info);
        dhcpPorts(info);
    }

    void physicalPlace(const DeviceInfo &info, const Element &workspaceElement, const QString &physical)
    {
        const QStringList chain = uuidChain(physical);
        const Element *node = nodeAtChain(workspace(), chain);
        if (!node) {
            m_out << QString("%1's place in the physical view points nowhere").arg(info.name);
            return;
        }
        const Element *name = node->child(u"NAME");
        if (name && name->text != info.name)
            m_out << QString("%1 is called %2 in the physical view").arg(info.name, name->text);
        if (const Element *cpur = workspaceElement.child(u"PHYSICAL_CPUR")) {
            const Element *parentPath = cpur->child(u"PARENT_PATH");
            const Element *container = cpur->child(u"CONTAINER_ID");
            // As Packet Tracer writes it: CONTAINER_ID is the device's container (the second to last
            // entry of PHYSICAL). PARENT_PATH is the path down to the container when that is a place
            // (NODE TYPE 0 to 3), and stops at the container's own parent when it is a rack, table or
            // control panel cabinet (other types).
            const QStringList containerPath = chain.mid(0, chain.size() - 1);
            const Element *containerNode = nodeAtChain(workspace(), containerPath);
            bool isNumber = false;
            const int containerType = containerNode ? containerNode->textOf(u"TYPE").toInt(&isNumber) : 0;
            const bool isFurniture = isNumber && containerType > 3;
            const QStringList expectedParent = isFurniture ? containerPath.mid(0, containerPath.size() - 1) : containerPath;
            const bool pathAgrees = !parentPath || uuidChain(parentPath->text) == expectedParent;
            const bool containerAgrees = !container || container->text.trimmed() == (containerPath.isEmpty() ? QString() : containerPath.last());
            if (!pathAgrees || !containerAgrees)
                m_out << QString("%1's place in the physical view does not match its container").arg(info.name);
        }
    }

    const QSet<QString> &clusterIds()
    {
        if (!m_clusterIdsBuilt) {
            m_clusterIdsBuilt = true;
            if (const Element *clusters = m_root.child(u"CLUSTERS"))
                gatherClusterIds(*clusters);
        }
        return m_clusterIds;
    }
    void gatherClusterIds(const Element &e)
    {
        for (const auto &c : e.children) {
            if (c->name == u"CLUSTERID")
                m_clusterIds.insert(c->text.trimmed());
            gatherClusterIds(*c);
        }
    }
    bool m_clusterIdsBuilt = false;
    QSet<QString> m_clusterIds;

    void licenseSerial(const DeviceInfo &info)
    {
        static const QRegularExpression udi(R"(^\s*license udi pid \S+ sn (\S+)\s*$)");
        const Element *config = info.engine->child(u"RUNNINGCONFIG");
        const QString serial = info.engine->textOf(u"SERIALNUMBER");
        if (!config)
            return;
        for (const Element *line : config->all(u"LINE")) {
            const QRegularExpressionMatch match = udi.match(line->text);
            if (match.hasMatch() && match.captured(1) != serial) {
                m_out << QString("%1's serial number does not match its license line").arg(info.name);
                return;
            }
        }
    }

    // The names of the device's ports, or null when some port cannot be named (checks skip it).
    const std::vector<PtPortRef> *portsOf(const DeviceInfo &info)
    {
        auto it = m_ports.find(info.engine);
        if (it == m_ports.end()) {
            // ptPortNames only reads; it is non-const because its refs point into the tree.
            auto named = ptPortNames(*const_cast<Element *>(info.engine));
            it = m_ports.insert(info.engine, std::move(named));
        }
        const std::vector<PtPortRef> &ports = it.value();
        if (ports.empty())
            return nullptr;
        for (const PtPortRef &port : ports)
            if (port.name.isEmpty())
                return nullptr;
        return &ports;
    }

    // False only when the device's ports are all named and `name` is not one of them.
    bool hasPort(const DeviceInfo &info, const QString &name)
    {
        const auto *ports = portsOf(info);
        if (!ports)
            return true;
        for (const PtPortRef &port : *ports)
            if (port.name == name)
                return true;
        return false;
    }

    void dhcpPorts(const DeviceInfo &info)
    {
        QStringList names;
        const auto gather = [&](const Element &e, QStringView name, QStringView leaf) {
            std::vector<const Element *> found;
            collectNamed(e, name, found);
            for (const Element *f : found)
                if (const QString v = f->textOf(leaf); !v.isEmpty())
                    names << v;
        };
        if (const Element *client = info.engine->child(u"DHCP_CLIENT"))
            gather(*client, u"PORT_DATA_ENTRY", u"PORT");
        if (const Element *v6 = info.engine->child(u"DHCPV6_MAIN"))
            gather(*v6, u"PORT", u"PORT_NAME");
        if (const Element *servers = info.engine->child(u"DHCP_SERVERS"))
            gather(*servers, u"ASSOCIATED_PORT", u"NAME");
        if (const Element *nd = info.engine->child(u"NDV6"))
            gather(*nd, u"PORT_DATA_PAIR", u"PORT_NAME");
        // A VLAN interface (SVI) is no PORT element, yet Packet Tracer files list it in DHCP settings
        // (WLC-PT and 5505 servers name Vlan1).
        static const QRegularExpression vlanInterface(R"(^Vlan\d+$)");
        for (const QString &name : names) {
            if (!vlanInterface.match(name).hasMatch() && !hasPort(info, name)) {
                m_out << QString("%1's DHCP settings name a port it does not have").arg(info.name);
                return;
            }
        }
    }

    static void collectNamed(const Element &e, QStringView name, std::vector<const Element *> &found)
    {
        for (const auto &c : e.children) {
            if (c->name == name)
                found.push_back(c.get());
            collectNamed(*c, name, found);
        }
    }

    const DeviceInfo *deviceOf(const QString &ref, bool *ambiguous)
    {
        const auto it = m_byRef.constFind(ref);
        *ambiguous = it != m_byRef.constEnd() && !it.value();
        return it == m_byRef.constEnd() ? nullptr : it.value();
    }

    void cables()
    {
        const Element *network = m_root.child(u"NETWORK");
        const Element *links = network ? network->child(u"LINKS") : nullptr;
        if (!links)
            return;
        for (const Element *link : links->all(u"LINK")) {
            const Element *cable = link->child(u"CABLE");
            if (!cable)
                continue;
            const auto ports = cable->all(u"PORT");
            const QString fromRef = cable->textOf(u"FROM"), toRef = cable->textOf(u"TO");
            bool fromAmbiguous = false, toAmbiguous = false;
            const DeviceInfo *from = deviceOf(fromRef, &fromAmbiguous);
            const DeviceInfo *to = deviceOf(toRef, &toAmbiguous);
            const QString fromPort = ports.size() > 0 ? ports[0]->text.trimmed() : QString();
            const QString toPort = ports.size() > 1 ? ports[1]->text.trimmed() : QString();
            const QString where = QString("the cable from %1 %2").arg(from ? from->name : fromRef, fromPort);
            const QString ghost = where + " names a device that does not exist";
            if (!from && !fromAmbiguous)
                m_out << ghost;
            if (!to && !toAmbiguous)
                m_out << ghost;
            if (from && !fromPort.isEmpty() && !hasPort(*from, fromPort))
                m_out << where + QString(" names a port %1 does not have").arg(from->name);
            if (to && !toPort.isEmpty() && !hasPort(*to, toPort))
                m_out << where + QString(" names a port %1 does not have").arg(to->name);
            const QString dceRef = cable->textOf(u"DCEDEV");
            if (!dceRef.isEmpty()) {
                bool dceAmbiguous = false;
                const DeviceInfo *dce = deviceOf(dceRef, &dceAmbiguous);
                if (!dce && !dceAmbiguous) {
                    m_out << ghost;
                } else if (dce) {
                    const QString dcePort = cable->textOf(u"DCEPORT");
                    if (!dcePort.isEmpty() && !hasPort(*dce, dcePort))
                        m_out << where + QString(" names a port %1 does not have").arg(dce->name);
                }
            }
            memoryAddress(where, cable->child(u"FROM_DEVICE_MEM_ADDR"), from);
            memoryAddress(where, cable->child(u"TO_DEVICE_MEM_ADDR"), to);
        }
    }

    void memoryAddress(const QString &where, const Element *written, const DeviceInfo *end)
    {
        if (!written || !end)
            return;
        const QString address = addressOf(*end);
        if (!address.isEmpty() && written->text.trimmed() != address)
            m_out << where + QString(" gives a wrong memory address for %1").arg(end->name);
    }

    void homeRack()
    {
        const Element *physical = workspace();
        const Element *rack = physical ? physical->child(u"HOMERACK") : nullptr;
        if (rack && !rack->text.trimmed().isEmpty() && !nodeAtChain(physical, uuidChain(rack->text)))
            m_out << "the home rack points nowhere";
    }

    void geographicView()
    {
        const Element *geo = m_root.child(u"GEOVIEW_GRAPHICSITEMS");
        if (!geo)
            return;
        std::vector<const Element *> paths, lines;
        collectNamed(*geo, u"Path", paths);
        collectNamed(*geo, u"GEOCONNECTIONITEM", lines);
        const auto resolves = [&](const QString &text) {
            return nodeAtChain(workspace(), uuidChain(text)) != nullptr;
        };
        for (const Element *path : paths)
            if (!resolves(path->text))
                m_out << "a line in the geographic view points nowhere";
        for (const Element *line : lines)
            for (const auto name : {u"PhysicalObject1", u"PhysicalObject2"})
                if (const Element *end = line->child(name); end && !resolves(end->text)) {
                    m_out << "a line in the geographic view points nowhere";
                    break;
                }
    }

    void externalPorts()
    {
        const Element *manager = m_root.child(u"EXT_PORT_MGR");
        if (!manager)
            return;
        for (const Element *context : manager->all(u"CONTEXT")) {
            const QString name = context->textOf(u"DEV_NAME");
            if (!name.isEmpty() && !m_names.contains(name))
                m_out << QString("the port settings of a device named %1 name a device that does not exist").arg(name);
        }
    }
};

} // namespace

QStringList ptConsistencyProblems(const Element &root)
{
    QStringList out;
    ConsistencyCheck(root, out).run();
    return out;
}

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
