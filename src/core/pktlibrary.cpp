#include "core/pktlibrary.h"

#include "core/pktcheck.h"
#include "core/pktdocument.h"
#include "core/pktfile.h"
#include "core/pktports.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QMap>
#include <QSaveFile>

#include <algorithm>
#include <tuple>
#include <utility>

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

// ---- PtTemplateLibrary ----

namespace {

constexpr auto kPdd = u"Power Distribution Device";
// UNVERIFIED (design §4): the height of a rack device when the library shows no step at all.
constexpr int kFallbackRackHeight = 4;

// A Packet Tracer 9 document read from `path`, or null if it does not decode, parse, is older
// than 9 or fails the privacy gate.
std::unique_ptr<Element> readGated(const QString &path, const QStringList &privateStrings, int *majorVersion = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;
    QByteArray xml;
    if (!decodePktFile(file.readAll(), &xml).ok)
        return nullptr;
    QString error;
    auto root = ptxml::parse(xml, &error);
    if (!root || root->name != u"PACKETTRACER5")
        return nullptr;
    const int major = root->textOf(u"VERSION").section('.', 0, 0).toInt();
    if (major < 9 || !ptPrivacyProblems(*root, privateStrings).isEmpty())
        return nullptr;
    if (majorVersion)
        *majorVersion = major;
    return root;
}

// Every NODE below `e` by its UUID_STR.
void indexNodes(const Element &e, QHash<QString, const Element *> &nodes)
{
    for (const auto &c : e.children) {
        if (c->name == u"NODE")
            nodes.insert(c->textOf(u"UUID_STR"), c.get());
        indexNodes(*c, nodes);
    }
}

// The NODE whose CHILDREN hold `node`, or null.
const Element *containerOf(const Element *node)
{
    const Element *children = node ? node->parent : nullptr;
    const Element *container = children && children->name == u"CHILDREN" ? children->parent : nullptr;
    return container && container->name == u"NODE" ? container : nullptr;
}

PtContainerKind containerKind(const Element *container)
{
    if (!container)
        return PtContainerKind::Office;
    const int type = nodeType(*container);
    if (type == kRackType)
        return PtContainerKind::Rack;
    const bool place = type >= 0 && type <= 3;
    const Element *children = container->child(u"CHILDREN");
    if (!place && children && children->all(u"NODE").size() == 1)
        return PtContainerKind::Own;
    return PtContainerKind::Office;
}

// Every MODULE that sits in a SLOT below `e`, in document order.
void collectModules(const Element &e, std::vector<const Element *> &out)
{
    for (const auto &c : e.children) {
        if (c->name == u"MODULE" && e.name == u"SLOT")
            out.push_back(c.get());
        collectModules(*c, out);
    }
}

void collectRacks(const Element &e, std::vector<const Element *> &out)
{
    for (const auto &c : e.children) {
        if (c->name == u"NODE" && nodeType(*c) == kRackType)
            out.push_back(c.get());
        collectRacks(*c, out);
    }
}

// The most common key of `counts`; the larger one on a tie, so devices never overlap. 0 if empty.
// UNVERIFIED (design §4): the tie-break; no library model has a tie.
int mostCommon(const QMap<int, int> &counts)
{
    int best = 0, bestCount = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() >= bestCount) {
            best = it.key();
            bestCount = it.value();
        }
    return best;
}

QString deviceKey(const QString &ptType, const QString &model)
{
    return ptType + QLatin1Char('\n') + model;
}

} // namespace

struct PtTemplateLibrary::Index {
    struct Candidate {
        PtDeviceTemplate tpl;
        int folder = 0;
        int order = 0;       // file name (case-insensitive), then document order, across the folder list
        int portModules = 0; // fitted modules with ports, outside SFP slots
        int modules = 0;     // fitted modules of any kind
        bool usable = false;
    };
    struct RackDevice {
        QString model;
        int x = 0;
    };

    std::vector<std::unique_ptr<Element>> roots;
    bool usable = false;
    QHash<QString, std::vector<Candidate>> devices; // deviceKey -> candidates in load order
    QHash<QString, const Element *> modules;        // MODULE/MODEL -> first MODULE seen
    std::optional<PtRackTemplate> rack;
    QHash<QString, int> heights;
    int defaultHeight = kFallbackRackHeight;
    int capacity = 0;

    void load(const QStringList &folders, QStringList *problems);
    void addFile(const Element &root, const QString &name, int folder, int *order,
                 QHash<QString, QMap<int, int>> *steps, std::vector<RackDevice> *rackDevices);
};

void PtTemplateLibrary::Index::load(const QStringList &folders, QStringList *problems)
{
    const QStringList privateStrings = ptPrivateStrings();
    QHash<QString, QMap<int, int>> steps; // model -> X step -> times seen
    std::vector<RackDevice> rackDevices;
    int order = 0;
    for (int folder = 0; folder < folders.size(); ++folder) {
        const QDir dir(folders[folder]);
        QStringList names = dir.entryList({"*.pkt"}, QDir::Files);
        names.removeAll(QStringLiteral("base.pkt"));
        std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
            const int c = a.compare(b, Qt::CaseInsensitive);
            return c != 0 ? c < 0 : a < b;
        });
        for (const QString &name : names) {
            auto root = readGated(dir.filePath(name), privateStrings);
            if (!root) {
                problems->append(QString("Template file %1 could not be read and was skipped.").arg(name));
                continue;
            }
            addFile(*root, name, folder, &order, &steps, &rackDevices);
            roots.push_back(std::move(root));
            usable = true;
        }
    }

    QMap<int, int> allSteps;
    for (auto it = steps.cbegin(); it != steps.cend(); ++it) {
        heights.insert(it.key(), mostCommon(it.value()));
        for (auto step = it.value().cbegin(); step != it.value().cend(); ++step)
            allSteps[step.key()] += step.value();
    }
    if (!allSteps.isEmpty())
        defaultHeight = mostCommon(allSteps);
    for (const RackDevice &device : rackDevices)
        capacity = std::max(capacity, device.x + heights.value(device.model, defaultHeight));
}

void PtTemplateLibrary::Index::addFile(const Element &root, const QString &name, int folder, int *order,
                                       QHash<QString, QMap<int, int>> *steps, std::vector<RackDevice> *rackDevices)
{
    QHash<QString, const Element *> nodes;
    if (const Element *workspace = root.child(u"PHYSICALWORKSPACE"))
        indexNodes(*workspace, nodes);
    const Element *network = root.child(u"NETWORK");
    const Element *list = network ? network->child(u"DEVICES") : nullptr;
    const std::vector<Element *> deviceList = list ? list->all(u"DEVICE") : std::vector<Element *>();

    QHash<const Element *, QString> nodeModel; // device NODE -> model
    QHash<QString, const Element *> pddByRack; // rack UUID -> first PDD DEVICE in it
    for (const Element *device : deviceList) {
        const Element *engine = device->child(u"ENGINE");
        const Element *type = engine ? engine->child(u"TYPE") : nullptr;
        const Element *place = device->child(u"WORKSPACE");
        if (!type || !place)
            continue;
        const QStringList physical = place->textOf(u"PHYSICAL").split(',');
        const Element *node = nodes.value(physical.last().trimmed());
        const QString model = type->attribute(u"model");
        if (node)
            nodeModel.insert(node, model);
        if (type->text.trimmed() == kPdd && physical.size() >= 2 && !pddByRack.contains(physical[physical.size() - 2].trimmed()))
            pddByRack.insert(physical[physical.size() - 2].trimmed(), device);

        std::vector<const Element *> fitted;
        collectModules(*engine, fitted);
        for (const Element *module : fitted)
            if (!modules.contains(module->textOf(u"MODEL")))
                modules.insert(module->textOf(u"MODEL"), module);

        Candidate candidate;
        candidate.tpl = {device, node, containerOf(node), containerKind(containerOf(node)), name};
        candidate.folder = folder;
        candidate.order = (*order)++;
        for (const Element *slot : ptRemovableSlots(*engine)) {
            const Element *inner = slot->child(u"MODULE");
            if (!inner)
                continue;
            ++candidate.modules;
            if (slot->textOf(u"TYPE") != u"eSfpModule" && inner->child(u"PORT"))
                ++candidate.portModules;
        }
        const QString ptType = type->text.trimmed();
        const Element *config = engine->child(u"RUNNINGCONFIG");
        const bool ios = ptType == u"Router" || ptType == u"Switch" || ptType == u"MultiLayerSwitch";
        candidate.usable = node && engine->textOf(u"POWER") == u"true" && engine->textOf(u"CURRENT_COMMAND_SET") != u"rom"
            && (!ios || (config && config->child(u"LINE")));
        devices[deviceKey(ptType, model)].push_back(candidate);
    }

    // Rack heights: the X step from each device to the next one in its rack. The first rack after
    // another one in the same container, with its PDD, is the rack template.
    std::vector<const Element *> racks;
    if (const Element *workspace = root.child(u"PHYSICALWORKSPACE"))
        collectRacks(*workspace, racks);
    for (const Element *rackNode : racks) {
        std::vector<RackDevice> stack;
        if (const Element *children = rackNode->child(u"CHILDREN"))
            for (const Element *node : children->all(u"NODE"))
                if (nodeModel.contains(node))
                    stack.push_back({nodeModel.value(node), node->textOf(u"X").toInt()});
        std::stable_sort(stack.begin(), stack.end(), [](const RackDevice &a, const RackDevice &b) { return a.x < b.x; });
        for (size_t i = 0; i + 1 < stack.size(); ++i)
            if (const int step = stack[i + 1].x - stack[i].x; step > 0)
                ++(*steps)[stack[i].model][step];
        rackDevices->insert(rackDevices->end(), stack.begin(), stack.end());

        if (rack)
            continue;
        const Element *siblings = rackNode->parent;
        const bool second = siblings && std::any_of(siblings->children.begin(), siblings->children.end(), [&](const auto &c) {
            return c.get() != rackNode && c->name == u"NODE" && nodeType(*c) == kRackType
                && siblings->indexOf(c.get()) < siblings->indexOf(rackNode);
        });
        const Element *pdd = pddByRack.value(rackNode->textOf(u"UUID_STR"));
        if (second && pdd) {
            const Element *pddNode = nodes.value(pdd->child(u"WORKSPACE")->textOf(u"PHYSICAL").split(',').last().trimmed());
            if (pddNode && containerOf(pddNode) == rackNode)
                rack = PtRackTemplate{rackNode, pdd, pddNode};
        }
    }
}

PtTemplateLibrary::PtTemplateLibrary(QStringList folders) : m_folders(std::move(folders)) {}

PtTemplateLibrary::~PtTemplateLibrary() = default;

QStringList PtTemplateLibrary::defaultFolders()
{
    if (qEnvironmentVariableIsSet("NETSIM_PT_LIBRARY"))
        return qEnvironmentVariable("NETSIM_PT_LIBRARY").split(QDir::listSeparator(), Qt::SkipEmptyParts);
    const QDir app(QCoreApplication::applicationDirPath());
#if defined(Q_OS_MACOS)
    return {app.absoluteFilePath("../Resources/pt-library")};
#elif defined(Q_OS_WIN)
    return {app.absoluteFilePath("pt-library")};
#else
    const QString shared = app.absoluteFilePath("../share/netsim/pt-library");
    return {QDir(shared).exists() ? shared : app.absoluteFilePath("pt-library")};
#endif
}

const QStringList &PtTemplateLibrary::folders() const
{
    return m_folders;
}

bool PtTemplateLibrary::loaded() const
{
    return m_loaded.load();
}

bool PtTemplateLibrary::ensureLoaded()
{
    std::call_once(m_once, [this] {
        auto index = std::make_unique<Index>();
        QStringList problems;
        index->load(m_folders, &problems);
        {
            const std::lock_guard<std::mutex> lock(m_problemsMutex);
            m_problems += problems;
        }
        m_index = std::move(index);
        m_loaded = true;
    });
    return m_index->usable;
}

QStringList PtTemplateLibrary::takeProblems()
{
    const std::lock_guard<std::mutex> lock(m_problemsMutex);
    return std::exchange(m_problems, {});
}

std::optional<PtDeviceTemplate> PtTemplateLibrary::deviceTemplate(const QString &ptType, const QString &model)
{
    ensureLoaded();
    const auto found = m_index->devices.constFind(deviceKey(ptType, model));
    if (found == m_index->devices.cend())
        return std::nullopt;
    // Earlier folders win: only the first folder with a usable candidate counts (§1.4).
    const Index::Candidate *best = nullptr;
    const auto rank = [](const Index::Candidate &c) { return std::make_tuple(c.folder, c.portModules, c.modules, c.order); };
    for (const Index::Candidate &candidate : *found)
        if (candidate.usable && (!best || rank(candidate) < rank(*best)))
            best = &candidate;
    if (!best)
        return std::nullopt;
    return best->tpl;
}

const Element *PtTemplateLibrary::moduleTemplate(const QString &moduleId)
{
    ensureLoaded();
    return m_index->modules.value(moduleId);
}

std::optional<PtRackTemplate> PtTemplateLibrary::rackTemplate()
{
    ensureLoaded();
    return m_index->rack;
}

int PtTemplateLibrary::rackHeight(const QString &model)
{
    ensureLoaded();
    return m_index->heights.value(model, m_index->defaultHeight);
}

int PtTemplateLibrary::rackCapacity()
{
    ensureLoaded();
    return m_index->capacity;
}

std::unique_ptr<PktDocument> PtTemplateLibrary::baseDocument()
{
    for (const QString &folder : m_folders) {
        const QString path = QDir(folder).filePath("base.pkt");
        if (!QFile::exists(path))
            continue;
        int major = 0;
        auto root = readGated(path, ptPrivateStrings(), &major);
        if (!root || !ptConsistencyProblems(*root).isEmpty())
            return nullptr;
        auto document = std::make_unique<PktDocument>();
        document->root = std::move(root);
        document->majorVersion = major;
        return document;
    }
    return nullptr;
}

} // namespace sim
