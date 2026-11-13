#pragma once

#include <QString>
#include <vector>

namespace sim {

enum class DeviceKind { Pc, Switch, Router, Hub, MultilayerSwitch, AccessPoint };
enum class PortMedia { Copper, Fiber, Serial, Wireless };

QString portMediaName(PortMedia media); // "copper", "fibre", "serial", "wireless"

struct PortSpec {
    QString name; // module ports contain %1, replaced by the slot number
    PortMedia media = PortMedia::Copper;
};

// A slot-in expansion module (e.g. an HWIC with two serial ports).
struct ModuleSpec {
    QString id;
    QString description;
    QString slotType; // which slots accept it: "HWIC", "NIM", "HOSTNIC"
    std::vector<PortSpec> ports;
};

// A concrete product within a device family (e.g. router 2911).
struct DeviceModel {
    QString id;
    QString displayName;
    QString description;
    DeviceKind kind = DeviceKind::Pc;
    QString icon;           // pc | laptop | server | hub | switch | l3switch | router
    QString hostnamePrefix; // "PC", "Router", ...
    std::vector<PortSpec> ports; // built-in ports
    int slotCount = 0;      // number of module slots
    int firstSlot = 0;      // number of the first slot as it appears in port names
    QString slotType;
    // Module fitted when the device is created (a computer's network card).
    QString defaultModule;
};

const std::vector<DeviceModel> &deviceModels();
const DeviceModel *findModel(const QString &id);
// Model used when only the kind is known (files written before models existed).
const DeviceModel *defaultModel(DeviceKind kind);

const std::vector<ModuleSpec> &moduleSpecs();
const ModuleSpec *findModule(const QString &id);
std::vector<const ModuleSpec *> modulesFor(const DeviceModel &model);

} // namespace sim
