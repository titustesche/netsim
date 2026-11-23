#include "core/catalog.h"

#include <QStringList>
#include <algorithm>
#include <utility>

namespace sim {

QString portMediaName(PortMedia media)
{
    switch (media) {
    case PortMedia::Copper: return "copper";
    case PortMedia::Fiber: return "fibre";
    case PortMedia::Serial: return "serial";
    case PortMedia::Wireless: return "wireless";
    case PortMedia::Other: return "other";
    }
    return {};
}

std::optional<PortMedia> portMediaOf(const QString &ptType)
{
    if (ptType == "eCopperEthernet" || ptType == "eCopperFastEthernet" || ptType == "eCopperGigabitEthernet")
        return PortMedia::Copper;
    if (ptType == "eFiberFastEthernet" || ptType == "eFiberGigabitEthernet")
        return PortMedia::Fiber;
    if (ptType == "eSerial" || ptType == "eSmartSerial")
        return PortMedia::Serial;
    if (ptType.startsWith("eHostWireless"))
        return PortMedia::Wireless; // a computer's card; an access point's radio is not one
    return std::nullopt;
}

// ---- hand table: what Packet Tracer's files do not tell ----

namespace {

// The families NetSim simulates, by Packet Tracer's ENGINE/TYPE.
struct Family {
    const char *ptType;
    DeviceKind kind;
    const char *icon;
    const char *hostnamePrefix;
};
const Family kFamilies[] = {
    {"Pc", DeviceKind::Pc, "pc", "PC"},
    {"Laptop", DeviceKind::Pc, "laptop", "Laptop"},
    {"Server", DeviceKind::Pc, "server", "Server"},
    {"Hub", DeviceKind::Hub, "hub", "Hub"},
    {"Switch", DeviceKind::Switch, "switch", "Switch"},
    {"MultiLayerSwitch", DeviceKind::MultilayerSwitch, "l3switch", "MLSwitch"},
    {"AccessPoint", DeviceKind::AccessPoint, "accesspoint", "AP"},
    {"Router", DeviceKind::Router, "router", "Router"},
};

// Models listed first, in this order, with their own names and descriptions. Others are
// named by their id and described by their ports.
struct Featured {
    const char *id;
    const char *displayName;
    const char *description;
};
const Featured kFeatured[] = {
    {"PC-PT", "PC", "Desktop computer"},
    {"Laptop-PT", "Laptop", "Laptop computer"},
    {"Server-PT", "Server", "Server (answers ping)"},
    {"Hub-PT", "Hub", "Repeater: every frame goes out of every port"},
    {"2960-24TT", "2960-24TT", "24 Fast Ethernet + 2 Gigabit ports"},
    {"2950-24", "2950-24", "24 Fast Ethernet ports"},
    {"Switch-PT", "Switch-PT", "4 copper + 2 fibre Fast Ethernet ports, 10 module slots"},
    {"3560-24PS", "3560-24PS", "Layer 3 switch: 24 Fast Ethernet + 2 Gigabit ports"},
    {"AccessPoint-PT", "Access point", "Joins wireless computers to the wired network"},
    {"2911", "2911", "3 Gigabit ports, 4 HWIC slots"},
    {"1941", "1941", "2 Gigabit ports, 2 HWIC slots"},
    {"2811", "2811", "2 Fast Ethernet ports, 4 HWIC slots, 1 network module slot"},
    {"ISR4331", "ISR 4331", "3 Gigabit ports, 2 NIM slots"},
    {"PT8200", "8200", "4 Gigabit ports"},
};

// AccessPoint-PT: no file shows its port names (its layout is not namesComplete), so this
// table completes it. Its wired port FastEthernet0 is the PT-REPEATER-NM-1CFE in its slot "0",
// as in its layout; its radio (the layout's one built-in port) is not a catalog port: the
// access point class adds the radio's association ports Wireless0/1..16 as internal ports.
const char *const kHandCompletedModel = "AccessPoint-PT";

// Modules offered in a model although no Packet Tracer file has shown them fitted in it: the
// wireless cards, whose port names no file shows either (kPortNames).
// UNVERIFIED (design §8): each pair must be checked in the Packet Tracer round.
const std::pair<const char *, const char *> kVouched[] = {
    {"PC-PT", "PT-HOST-NM-1W"},
    {"Server-PT", "PT-HOST-NM-1W"},
    {"Laptop-PT", "PT-LAPTOP-NM-1W"},
};

// Port names no file shows; the hosts' DHCP entries, which the generator does not read, name
// them. UNVERIFIED (design §8): check in the Packet Tracer round.
const std::pair<const char *, const char *> kPortNames[] = {
    {"PT-HOST-NM-1W", "Wireless%1"},   // in the host slot "0": Wireless0
    {"PT-LAPTOP-NM-1W", "Wireless%1"},
};

// Modules whose ports NetSim could name but does not simulate as Packet Tracer does.
const std::pair<const char *, const char *> kNotSimulated[] = {
    {"HWIC-4ESW", "EtherSwitch ports on a router: switchports in VLAN 1, routed through interface Vlan1"},
};

// Descriptions of modules whose ports do not say what they are for.
const std::pair<const char *, const char *> kModuleDescriptions[] = {
    {"PT-HOST-NM-1CFE", "Wired network card"},     {"PT-HOST-NM-1CGE", "Gigabit network card"},
    {"PT-HOST-NM-1W", "Wireless network card"},    {"PT-LAPTOP-NM-1CFE", "Wired network card"},
    {"PT-LAPTOP-NM-1W", "Wireless network card"},
};

// Replacements for NetSim's former modules (Task 5 migrates files that use them):
//   NIC-FE       -> PT-HOST-NM-1CFE (PC-PT, Server-PT), PT-LAPTOP-NM-1CFE (Laptop-PT)
//   NIC-WLAN     -> PT-HOST-NM-1W (PC-PT, Server-PT), PT-LAPTOP-NM-1W (Laptop-PT)
//   HWIC-1FE     -> HWIC-1GE-SFP: 2911 and 1941 offer no module with a routed copper Ethernet
//                   port, so FastEthernet0/n/0 (copper) becomes GigabitEthernet0/n/0 (fibre)
//   NIM-1GE-SFP  -> none (NIM-2T is not one): the module and its cables are dropped
//   HWIC-2T, HWIC-1GE-SFP and NIM-2T keep their ids. Files saved slot numbers; slots are now
//   indexes into the model's slots: 2911/1941 HWIC slot n = index n, ISR4331 NIM slot n
//   (1, 2) = index n + 1 (labels 0/1, 0/2; indexes 0 and 1 are its SFP slots).
//   Hub-PT has Packet Tracer's 6 default ports (was 8): FastEthernet6/7 need a
//   PT-REPEATER-NM-1CFE in slot indexes 6/7.

QString lookup(const std::pair<const char *, const char *> *begin, const std::pair<const char *, const char *> *end,
               const QString &key)
{
    for (auto it = begin; it != end; ++it) {
        if (key == QLatin1String(it->first))
            return QString::fromLatin1(it->second);
    }
    return {};
}

// "24 Fast Ethernet + 2 Gigabit ports", "1 Gigabit fibre port"
QString portSummary(const std::vector<PortSpec> &ports)
{
    std::vector<std::pair<QString, int>> groups;
    for (const PortSpec &port : ports) {
        QString key = port.name.startsWith("GigabitEthernet") ? "Gigabit"
                    : port.name.startsWith("FastEthernet")    ? "Fast Ethernet"
                    : port.name.startsWith("Ethernet")        ? "Ethernet"
                    : port.name.startsWith("Serial")          ? "serial"
                                                              : "wireless";
        if (port.media == PortMedia::Fiber)
            key += " fibre";
        auto it = std::find_if(groups.begin(), groups.end(), [&](const auto &g) { return g.first == key; });
        if (it == groups.end())
            groups.push_back({key, 1});
        else
            ++it->second;
    }
    if (groups.empty())
        return "No ports";
    QStringList parts;
    for (const auto &[key, count] : groups)
        parts << QString("%1 %2").arg(count).arg(key);
    return parts.join(" + ") + (ports.size() == 1 ? " port" : " ports");
}

bool isSfpSlot(const PtSlotLayout &slot) { return slot.ptType == "eSfpModule"; }

template <typename T> bool contains(const std::vector<T> &list, const T &value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

struct Catalog {
    std::vector<DeviceModel> models;
    std::vector<ModuleSpec> modules;
};

// A module NetSim can simulate: its ports are known, named and of a kind NetSim simulates.
std::optional<ModuleSpec> moduleFromLayout(const PtModuleLayout &layout)
{
    if (!layout.portsKnown || !lookup(std::begin(kNotSimulated), std::end(kNotSimulated), layout.id).isEmpty())
        return std::nullopt;
    ModuleSpec module{layout.id, {}, layout.ptType, layout.slotTypes, {}, layout.inLibrary};
    const QString handName = lookup(std::begin(kPortNames), std::end(kPortNames), layout.id);
    for (const PtPortLayout &port : layout.ports) {
        const QString name = handName.isEmpty() ? port.name : handName;
        const auto media = portMediaOf(port.ptType);
        if (name.isEmpty() || !media)
            return std::nullopt;
        module.ports.push_back({name, *media, port.ptType});
    }
    return module;
}

const Catalog &catalog()
{
    static const Catalog built = [] {
        Catalog c;
        std::vector<ModuleSpec> usable;
        for (const PtModuleLayout &layout : ptModuleLayouts()) {
            if (auto module = moduleFromLayout(layout))
                usable.push_back(std::move(*module));
        }
        const auto findUsable = [&](const QString &id) -> const ModuleSpec * {
            for (const ModuleSpec &module : usable) {
                if (module.id == id)
                    return &module;
            }
            return nullptr;
        };

        std::vector<QString> used;
        for (const PtModelLayout &layout : ptModelLayouts()) {
            const Family *family = nullptr;
            for (const Family &f : kFamilies)
                family = layout.ptType == QLatin1String(f.ptType) ? &f : family;
            const bool handCompleted = layout.id == QLatin1String(kHandCompletedModel);
            if (!family || !(layout.namesComplete || handCompleted))
                continue;

            DeviceModel model;
            model.id = layout.id;
            model.displayName = layout.id;
            model.kind = family->kind;
            model.icon = family->icon;
            model.hostnamePrefix = family->hostnamePrefix;
            model.ptType = layout.ptType;
            model.moduleSlots = layout.moduleSlots;
            model.defaultModules = layout.defaultModules;
            model.inPtLibrary = layout.inLibrary;
            bool simulated = true;
            if (!handCompleted) { // the access point's only built-in port is its radio
                for (const PtPortLayout &port : layout.builtIn) {
                    const auto media = portMediaOf(port.ptType);
                    simulated = simulated && media && !port.name.isEmpty();
                    model.ports.push_back({port.name, media.value_or(PortMedia::Copper), port.ptType});
                }
            }
            std::vector<PortSpec> defaultPorts = model.ports;
            for (const QString &id : model.defaultModules) {
                const ModuleSpec *module = id.isEmpty() ? nullptr : findUsable(id);
                simulated = simulated && (id.isEmpty() || module);
                if (module)
                    defaultPorts.insert(defaultPorts.end(), module->ports.begin(), module->ports.end());
            }
            if (!simulated)
                continue;

            std::vector<QString> candidates = layout.verifiedModules;
            for (const auto &[modelId, moduleId] : kVouched) {
                if (model.id == QLatin1String(modelId) && !contains(candidates, QString::fromLatin1(moduleId)))
                    candidates.push_back(QString::fromLatin1(moduleId));
            }
            int offeredSlots = 0;
            std::vector<QString> sfpFits; // fitted in an SFP slot of this model in Packet Tracer's files
            for (const PtSlotLayout &slot : model.moduleSlots) {
                bool any = false;
                for (const QString &id : candidates) {
                    const ModuleSpec *module = findUsable(id);
                    if (!module || !contains(module->slotTypes, slot.ptType))
                        continue;
                    if (isSfpSlot(slot)) {
                        if (contains(layout.verifiedModules, id) && !contains(sfpFits, id))
                            sfpFits.push_back(id);
                    } else if (!module->ports.empty()) {
                        any = true;
                        if (!contains(model.offeredModules, id))
                            model.offeredModules.push_back(id);
                    }
                }
                offeredSlots += any;
            }
            std::sort(model.offeredModules.begin(), model.offeredModules.end());

            model.description = portSummary(defaultPorts);
            if (offeredSlots > 0)
                model.description += QString(", %1 module slot%2").arg(offeredSlots).arg(offeredSlots == 1 ? "" : "s");
            if (model.kind == DeviceKind::MultilayerSwitch)
                model.description.prepend("Layer 3 switch: ");
            for (const Featured &f : kFeatured) {
                if (model.id == QLatin1String(f.id)) {
                    model.displayName = f.displayName;
                    model.description = f.description;
                }
            }
            for (const auto *ids : {&model.defaultModules, &model.offeredModules, &sfpFits}) {
                for (const QString &id : *ids) {
                    if (!id.isEmpty() && !contains(used, id))
                        used.push_back(id);
                }
            }
            c.models.push_back(std::move(model));
        }
        // Featured models first, in their order; the others stay in id order.
        const auto rank = [](const DeviceModel &m) {
            int n = 0;
            for (const Featured &f : kFeatured) {
                if (m.id == QLatin1String(f.id))
                    return n;
                ++n;
            }
            return n;
        };
        std::stable_sort(c.models.begin(), c.models.end(),
                         [&](const DeviceModel &a, const DeviceModel &b) { return rank(a) < rank(b); });

        for (ModuleSpec &module : usable) {
            if (!contains(used, module.id))
                continue;
            module.description = lookup(std::begin(kModuleDescriptions), std::end(kModuleDescriptions), module.id);
            if (module.description.isEmpty())
                module.description = portSummary(module.ports);
            c.modules.push_back(std::move(module));
        }
        std::sort(c.modules.begin(), c.modules.end(), [](const ModuleSpec &a, const ModuleSpec &b) { return a.id < b.id; });
        return c;
    }();
    return built;
}

} // namespace

const std::vector<DeviceModel> &deviceModels()
{
    return catalog().models;
}

const DeviceModel *findModel(const QString &id)
{
    for (const DeviceModel &model : deviceModels()) {
        if (model.id.compare(id, Qt::CaseInsensitive) == 0)
            return &model;
    }
    return nullptr;
}

const DeviceModel &placeholderModel()
{
    static const DeviceModel model = [] {
        DeviceModel m;
        m.id = "Placeholder";
        m.displayName = "Not simulated";
        m.description = "A Packet Tracer device NetSim keeps but does not simulate yet";
        m.kind = DeviceKind::Placeholder;
        m.icon = "placeholder";
        m.hostnamePrefix = "Device";
        return m;
    }();
    return model;
}

const DeviceModel *defaultModel(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Pc: return findModel("PC-PT");
    case DeviceKind::Switch: return findModel("2960-24TT");
    case DeviceKind::Router: return findModel("2911");
    case DeviceKind::Hub: return findModel("Hub-PT");
    case DeviceKind::MultilayerSwitch: return findModel("3560-24PS");
    case DeviceKind::AccessPoint: return findModel("AccessPoint-PT");
    case DeviceKind::Placeholder: return nullptr;
    }
    return nullptr;
}

const std::vector<ModuleSpec> &moduleSpecs()
{
    return catalog().modules;
}

const ModuleSpec *findModule(const QString &id)
{
    for (const ModuleSpec &module : moduleSpecs()) {
        if (module.id.compare(id, Qt::CaseInsensitive) == 0)
            return &module;
    }
    return nullptr;
}

std::vector<const ModuleSpec *> modulesFor(const DeviceModel &model, int slotIndex)
{
    std::vector<const ModuleSpec *> result;
    if (slotIndex < 0 || slotIndex >= model.slotCount())
        return result;
    const PtSlotLayout &slot = model.moduleSlots[size_t(slotIndex)];
    // A computer's simulation uses one network card (Pc::nic()), the one in its first slot.
    if (isSfpSlot(slot) || (model.kind == DeviceKind::Pc && slotIndex > 0))
        return result;
    for (const QString &id : model.offeredModules) {
        const ModuleSpec *module = findModule(id);
        if (module && contains(module->slotTypes, slot.ptType))
            result.push_back(module);
    }
    return result;
}

std::vector<const ModuleSpec *> offeredModulesFor(const DeviceModel &model, int slotIndex)
{
    std::vector<const ModuleSpec *> result = modulesFor(model, slotIndex);
    result.erase(std::remove_if(result.begin(), result.end(), [](const ModuleSpec *m) { return !m->inPtLibrary; }),
                 result.end());
    return result;
}

bool moduleFits(const DeviceModel &model, int slotIndex, const ModuleSpec &module)
{
    if (slotIndex < 0 || slotIndex >= model.slotCount())
        return false;
    if (module.id == model.defaultModules[size_t(slotIndex)])
        return true;
    // Design §8, fact by fact: a module Packet Tracer's files show in an SFP slot of this model
    // (GLC-TE in the IE-9320) still fits there, though NetSim offers no SFP changes.
    const PtSlotLayout &slot = model.moduleSlots[size_t(slotIndex)];
    if (isSfpSlot(slot)) {
        const PtModelLayout *layout = findPtModel(model.id);
        return layout && contains(layout->verifiedModules, module.id) && contains(module.slotTypes, slot.ptType);
    }
    const auto offered = modulesFor(model, slotIndex);
    return std::find(offered.begin(), offered.end(), &module) != offered.end();
}

} // namespace sim
