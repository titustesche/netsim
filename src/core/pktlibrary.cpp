#include "core/pktlibrary.h"

#include "core/pktcheck.h"
#include "core/pktfile.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace sim {

using ptxml::Element;

namespace {

void removeChildren(Element &e)
{
    while (!e.children.empty())
        e.remove(e.children.back().get());
}

// Removes every element named `name` below `e`.
void removeAll(Element &e, QStringView name)
{
    for (Element *c : e.all(name))
        e.remove(c);
    for (const auto &c : e.children)
        removeAll(*c, name);
}

// The NODE a comma-separated UUID path ends at, walking down from the workspace; null if a step is missing.
Element *nodeAtPath(Element &workspace, const QString &path)
{
    Element *node = &workspace;
    bool any = false;
    for (const QString &part : path.split(',')) {
        const QString uuid = part.trimmed();
        if (uuid.isEmpty())
            continue;
        Element *list = node->name == u"NODE" ? node->child(u"CHILDREN") : node;
        Element *next = nullptr;
        for (Element *candidate : list ? list->all(u"NODE") : std::vector<Element *>())
            if (candidate->textOf(u"UUID_STR") == uuid) {
                next = candidate;
                break;
            }
        if (!next)
            return nullptr;
        node = next;
        any = true;
    }
    return any ? node : nullptr;
}

constexpr int kRackType = 4;
constexpr int kDeviceType = 6;

int nodeType(const Element &node)
{
    bool isNumber = false;
    const int type = node.textOf(u"TYPE").toInt(&isNumber);
    return isNumber ? type : -1;
}

// The rack HOMERACK names. Every library file's HOMERACK names the main wiring closet, and Packet
// Tracer put the rack devices of that file in the closet's first rack.
// UNVERIFIED (design §5): that the home rack is the first rack of the HOMERACK container.
Element *homeRack(Element &workspace)
{
    Element *home = nodeAtPath(workspace, workspace.textOf(u"HOMERACK"));
    if (!home || nodeType(*home) == kRackType)
        return home;
    if (Element *children = home->child(u"CHILDREN"))
        for (Element *node : children->all(u"NODE"))
            if (nodeType(*node) == kRackType)
                return node;
    return nullptr;
}

// Keeps the places (NODE TYPE 0 to 3, the location tree), the home rack and the kept device's NODE;
// removes every other NODE (devices, other racks, tables, control panels) with what it holds.
void pruneNodes(Element &node, const Element *rack, const QString &keptDevice)
{
    Element *children = node.child(u"CHILDREN");
    if (!children)
        return;
    for (Element *child : children->all(u"NODE")) {
        const int type = nodeType(*child);
        const bool place = type >= 0 && type <= 3;
        const bool kept = place || child == rack || (type == kDeviceType && child->textOf(u"UUID_STR") == keptDevice);
        if (!kept)
            children->remove(child);
        else if (type != kDeviceType)
            pruneNodes(*child, rack, keptDevice);
    }
}

void resetEnvironmentTimes(Element &e)
{
    if (e.name == u"ENVIRONMENT")
        if (Element *time = e.child(u"TIME_IN_SECONDS"))
            time->text = "0";
    for (const auto &c : e.children)
        resetEnvironmentTimes(*c);
}

// Removes the clusters below `e` (an element with its own CLUSTERID), keeping `root`.
// UNVERIFIED (design §5): no library file has a cluster besides the root one.
void removeSubClusters(Element &e, const Element *root)
{
    for (const auto &c : e.children)
        removeSubClusters(*c, root);
    std::vector<Element *> clusters;
    for (const auto &c : e.children)
        if (c.get() != root && c->child(u"CLUSTERID"))
            clusters.push_back(c.get());
    for (Element *c : clusters)
        e.remove(c);
}

struct LibraryFile {
    QString name;
    QByteArray pkt;
    size_t devices = 0;
};

size_t deviceCount(const Element &root)
{
    const Element *network = root.child(u"NETWORK");
    const Element *devices = network ? network->child(u"DEVICES") : nullptr;
    return devices ? devices->all(u"DEVICE").size() : 0;
}

Result checkedFile(const QString &name, const Element &root, const QStringList &privateStrings, LibraryFile *out)
{
    const QStringList problems = ptPrivacyProblems(root, privateStrings);
    if (!problems.isEmpty())
        return Result::fail(QString("%1 is not private after stripping: %2").arg(name, problems.join("; ")));
    *out = {name, encodePktFile(ptxml::write(root)), deviceCount(root)};
    return Result::success();
}

} // namespace

std::unique_ptr<Element> ptMakeBaseDocument(const Element &stripped)
{
    auto root = stripped.clone();
    Element *workspace = root->child(u"PHYSICALWORKSPACE");
    Element *network = root->child(u"NETWORK");
    Element *devices = network ? network->child(u"DEVICES") : nullptr;
    Element *rack = workspace ? homeRack(*workspace) : nullptr;
    Element *top = workspace ? workspace->child(u"NODE") : nullptr;
    if (!rack || !devices || !top)
        return nullptr;

    // The first Power Distribution Device of the home rack stays; every other device goes.
    const QString rackUuid = rack->textOf(u"UUID_STR");
    QString keptDevice;
    for (Element *device : devices->all(u"DEVICE")) {
        const Element *engine = device->child(u"ENGINE");
        const Element *place = device->child(u"WORKSPACE");
        const QStringList physical = place ? place->textOf(u"PHYSICAL").split(',') : QStringList();
        const bool homePdd = engine && engine->textOf(u"TYPE") == u"Power Distribution Device" && physical.size() >= 2
            && physical[physical.size() - 2].trimmed() == rackUuid;
        if (homePdd && keptDevice.isEmpty())
            keptDevice = physical.last().trimmed();
        else
            devices->remove(device);
    }
    if (keptDevice.isEmpty())
        return nullptr;
    pruneNodes(*top, rack, keptDevice);
    resetEnvironmentTimes(*workspace);

    if (Element *links = network->child(u"LINKS"))
        removeChildren(*links);
    if (Element *scenarios = root->child(u"SCENARIOSET"))
        for (Element *scenario : scenarios->all(u"SCENARIO"))
            for (Element *pdu : scenario->all(u"PDU"))
                scenario->remove(pdu);
    if (Element *geo = root->child(u"GEOVIEW_GRAPHICSITEMS"))
        removeAll(*geo, u"GEOCONNECTIONITEM");
    if (Element *ports = root->child(u"EXT_PORT_MGR"))
        for (Element *context : ports->all(u"CONTEXT"))
            ports->remove(context);
    if (Element *clusters = root->child(u"CLUSTERS"))
        removeSubClusters(*clusters, clusters->child(u"ROOTCLUSTER"));
    for (const auto *drawing : {u"LINES", u"RECTANGLES", u"ELLIPSES", u"POLYGONS"})
        if (Element *shapes = root->child(drawing))
            removeChildren(*shapes);
    return root;
}

Result ptBuildLibrary(const QString &sourceDir, const QString &outDir, const QString &baseSource, QStringList *log)
{
    const QDir source(sourceDir);
    const QStringList names = source.entryList({"*.pkt"}, QDir::Files, QDir::Name);
    if (!names.contains(baseSource))
        return Result::fail(QString("%1 has no %2").arg(QDir::toNativeSeparators(sourceDir), baseSource));
    if (names.contains("base.pkt"))
        return Result::fail(QString("%1 already has a base.pkt").arg(QDir::toNativeSeparators(sourceDir)));
    const QStringList privateStrings = ptPrivateStrings();

    // Everything is built and checked in memory first, so a failure writes nothing.
    std::vector<LibraryFile> files;
    for (const QString &name : names) {
        QFile file(source.filePath(name));
        if (!file.open(QIODevice::ReadOnly))
            return Result::fail(QString("%1 cannot be read: %2").arg(name, file.errorString()));
        QByteArray xml;
        if (const Result decoded = decodePktFile(file.readAll(), &xml); !decoded.ok)
            return Result::fail(QString("%1: %2").arg(name, decoded.error));
        QString error;
        const auto root = ptxml::parse(xml, &error);
        if (!root)
            return Result::fail(QString("%1: %2").arg(name, error));
        ptStripPersonalData(*root);
        files.emplace_back();
        if (const Result checked = checkedFile(name, *root, privateStrings, &files.back()); !checked.ok)
            return checked;
        if (name != baseSource)
            continue;
        const auto base = ptMakeBaseDocument(*root);
        if (!base)
            return Result::fail(QString("%1 has no home rack with a Power Distribution Device").arg(name));
        if (const QStringList problems = ptConsistencyProblems(*base); !problems.isEmpty())
            return Result::fail(QString("base.pkt made from %1 is not consistent: %2").arg(name, problems.join("; ")));
        files.emplace_back();
        if (const Result checked = checkedFile("base.pkt", *base, privateStrings, &files.back()); !checked.ok)
            return checked;
    }

    if (!QDir().mkpath(outDir))
        return Result::fail(QString("%1 cannot be created").arg(QDir::toNativeSeparators(outDir)));
    const QDir out(outDir);
    for (const LibraryFile &file : files) {
        QSaveFile target(out.filePath(file.name));
        if (!target.open(QIODevice::WriteOnly) || target.write(file.pkt) != file.pkt.size() || !target.commit())
            return Result::fail(QString("%1 cannot be written: %2").arg(file.name, target.errorString()));
        if (log)
            log->append(QString("%1: devices %2, bytes %3").arg(QDir::toNativeSeparators(out.filePath(file.name))).arg(file.devices).arg(file.pkt.size()));
    }
    return Result::success();
}

} // namespace sim
