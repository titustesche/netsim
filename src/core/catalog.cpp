#include "core/catalog.h"

namespace sim {

QString portMediaName(PortMedia media)
{
    switch (media) {
    case PortMedia::Copper: return "copper";
    case PortMedia::Fiber: return "fibre";
    case PortMedia::Serial: return "serial";
    case PortMedia::Wireless: return "wireless";
    }
    return {};
}

static std::vector<PortSpec> range(const QString &pattern, int first, int last, PortMedia media = PortMedia::Copper)
{
    std::vector<PortSpec> ports;
    for (int n = first; n <= last; ++n)
        ports.push_back({pattern.arg(n), media});
    return ports;
}

static std::vector<PortSpec> operator+(std::vector<PortSpec> a, const std::vector<PortSpec> &b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

const std::vector<DeviceModel> &deviceModels()
{
    static const std::vector<DeviceModel> models = [] {
        std::vector<DeviceModel> m;
        const auto add = [&m](DeviceModel model) { m.push_back(std::move(model)); };

        // ---- end devices ----
        // The network card of a computer is a module, so it can be swapped for a wireless one.
        add({"PC-PT", "PC", "Desktop computer", DeviceKind::Pc, "pc", "PC", {}, 1, 0, "HOSTNIC", "NIC-FE"});
        add({"Laptop-PT", "Laptop", "Laptop computer", DeviceKind::Pc, "laptop", "Laptop", {}, 1, 0, "HOSTNIC", "NIC-FE"});
        add({"Server-PT", "Server", "Server (answers ping)", DeviceKind::Pc, "server", "Server", {}, 1, 0, "HOSTNIC", "NIC-FE"});

        // ---- hubs and switches ----
        add({"Hub-PT", "Hub", "Repeater: every frame goes out of every port", DeviceKind::Hub, "hub", "Hub",
             range("FastEthernet%1", 0, 7)});
        add({"2960-24TT", "2960-24TT", "24 Fast Ethernet + 2 Gigabit ports", DeviceKind::Switch, "switch", "Switch",
             range("FastEthernet0/%1", 1, 24) + range("GigabitEthernet0/%1", 1, 2)});
        add({"2950-24", "2950-24", "24 Fast Ethernet ports", DeviceKind::Switch, "switch", "Switch",
             range("FastEthernet0/%1", 1, 24)});
        add({"Switch-PT", "Switch-PT", "4 copper + 2 fibre Fast Ethernet ports", DeviceKind::Switch, "switch", "Switch",
             range("FastEthernet%1/1", 0, 3) + range("FastEthernet%1/1", 4, 5, PortMedia::Fiber)});
        add({"3560-24PS", "3560-24PS", "Layer 3 switch: 24 Fast Ethernet + 2 Gigabit ports", DeviceKind::MultilayerSwitch,
             "l3switch", "MLSwitch", range("FastEthernet0/%1", 1, 24) + range("GigabitEthernet0/%1", 1, 2)});

        add({"AccessPoint-PT", "Access point", "Joins wireless computers to the wired network", DeviceKind::AccessPoint,
             "accesspoint", "AP", range("FastEthernet%1", 0, 0) + range("Wireless0/%1", 1, 16, PortMedia::Wireless)});

        // ---- routers ----
        add({"2911", "2911", "3 Gigabit ports, 4 HWIC slots", DeviceKind::Router, "router", "Router",
             range("GigabitEthernet0/%1", 0, 2), 4, 0, "HWIC"});
        add({"1941", "1941", "2 Gigabit ports, 2 HWIC slots", DeviceKind::Router, "router", "Router",
             range("GigabitEthernet0/%1", 0, 1), 2, 0, "HWIC"});
        add({"2811", "2811", "2 Fast Ethernet ports, 4 HWIC slots", DeviceKind::Router, "router", "Router",
             range("FastEthernet0/%1", 0, 1), 4, 0, "HWIC"});
        add({"ISR4331", "ISR 4331", "3 Gigabit ports, 2 NIM slots", DeviceKind::Router, "router", "Router",
             range("GigabitEthernet0/0/%1", 0, 2), 2, 1, "NIM"});
        add({"PT8200", "8200", "4 Gigabit ports", DeviceKind::Router, "router", "Router",
             range("GigabitEthernet0/0/%1", 0, 3)});
        add({"Router-Generic", "Generic router", "4 Gigabit ports, no slots", DeviceKind::Router, "router", "Router",
             range("GigabitEthernet0/%1", 0, 3)});
        return m;
    }();
    return models;
}

const DeviceModel *findModel(const QString &id)
{
    for (const DeviceModel &model : deviceModels()) {
        if (model.id.compare(id, Qt::CaseInsensitive) == 0)
            return &model;
    }
    return nullptr;
}

const DeviceModel *defaultModel(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Pc: return findModel("PC-PT");
    case DeviceKind::Switch: return findModel("2960-24TT");
    case DeviceKind::Router: return findModel("Router-Generic");
    case DeviceKind::Hub: return findModel("Hub-PT");
    case DeviceKind::MultilayerSwitch: return findModel("3560-24PS");
    case DeviceKind::AccessPoint: return findModel("AccessPoint-PT");
    }
    return nullptr;
}

const std::vector<ModuleSpec> &moduleSpecs()
{
    static const std::vector<ModuleSpec> modules = {
        {"HWIC-2T", "2 serial ports", "HWIC",
         {{"Serial0/%1/0", PortMedia::Serial}, {"Serial0/%1/1", PortMedia::Serial}}},
        {"HWIC-1GE-SFP", "1 Gigabit fibre port", "HWIC", {{"GigabitEthernet0/%1/0", PortMedia::Fiber}}},
        {"HWIC-1FE", "1 Fast Ethernet copper port", "HWIC", {{"FastEthernet0/%1/0", PortMedia::Copper}}},
        {"NIM-2T", "2 serial ports", "NIM",
         {{"Serial0/%1/0", PortMedia::Serial}, {"Serial0/%1/1", PortMedia::Serial}}},
        {"NIM-1GE-SFP", "1 Gigabit fibre port", "NIM", {{"GigabitEthernet0/%1/0", PortMedia::Fiber}}},
        {"NIC-FE", "Wired network card", "HOSTNIC", {{"FastEthernet%1", PortMedia::Copper}}},
        {"NIC-WLAN", "Wireless network card", "HOSTNIC", {{"Wireless%1", PortMedia::Wireless}}},
    };
    return modules;
}

const ModuleSpec *findModule(const QString &id)
{
    for (const ModuleSpec &module : moduleSpecs()) {
        if (module.id.compare(id, Qt::CaseInsensitive) == 0)
            return &module;
    }
    return nullptr;
}

std::vector<const ModuleSpec *> modulesFor(const DeviceModel &model)
{
    std::vector<const ModuleSpec *> result;
    if (model.slotCount == 0)
        return result;
    for (const ModuleSpec &module : moduleSpecs()) {
        if (module.slotType == model.slotType)
            result.push_back(&module);
    }
    return result;
}

} // namespace sim
