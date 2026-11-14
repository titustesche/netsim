#pragma once

#include "core/ptcatalog.h"

#include <QString>
#include <optional>
#include <vector>

namespace sim {

enum class DeviceKind { Pc, Switch, Router, Hub, MultilayerSwitch, AccessPoint };
enum class PortMedia { Copper, Fiber, Serial, Wireless };

QString portMediaName(PortMedia media); // "copper", "fibre", "serial", "wireless"
// What NetSim simulates for a Packet Tracer port type ("eCopperFastEthernet"), or nullopt
// for ports it cannot simulate (modems, coaxial, an access point's radio, ...).
std::optional<PortMedia> portMediaOf(const QString &ptType);

struct PortSpec {
    QString name; // module ports contain %1, replaced by the slot label ("Serial%1/0" -> "Serial0/1/0")
    PortMedia media = PortMedia::Copper;
    QString ptType; // Packet Tracer's PORT/TYPE, e.g. "eSmartSerial"
};

// A slot-in module (e.g. an HWIC with two serial ports), as Packet Tracer names it.
struct ModuleSpec {
    QString id;
    QString description;
    QString ptType;                 // MODULE/TYPE, e.g. "eInterfaceCard"
    std::vector<QString> slotTypes; // the slot types (SLOT/TYPE) it fits
    std::vector<PortSpec> ports;
};

// A concrete product (e.g. router 2911), one to one with a Packet Tracer model.
struct DeviceModel {
    QString id; // Packet Tracer's model id
    QString displayName;
    QString description;
    DeviceKind kind = DeviceKind::Pc;
    QString icon;           // pc | laptop | server | hub | switch | l3switch | router | accesspoint
    QString hostnamePrefix; // "PC", "Router", ...
    QString ptType;         // Packet Tracer's ENGINE/TYPE, e.g. "Router"
    std::vector<PortSpec> ports;           // built-in ports
    std::vector<PtSlotLayout> moduleSlots; // removable slots, in Packet Tracer's document order
    std::vector<QString> defaultModules;   // per slot: fitted when the device is created ("" = empty)
    std::vector<QString> offeredModules;   // modules that may be fitted (seen in this model, or vouched for)
    int slotCount() const { return int(moduleSlots.size()); }
};

const std::vector<DeviceModel> &deviceModels();
const DeviceModel *findModel(const QString &id);
// Model used when only the kind is known (files written before models existed).
const DeviceModel *defaultModel(DeviceKind kind);

const std::vector<ModuleSpec> &moduleSpecs();
const ModuleSpec *findModule(const QString &id);
// Modules the user may fit in a slot (index into model.moduleSlots); empty for SFP slots.
std::vector<const ModuleSpec *> modulesFor(const DeviceModel &model, int slotIndex);
// Whether `module` may be in the slot: offered there, or the slot's default module.
bool moduleFits(const DeviceModel &model, int slotIndex, const ModuleSpec &module);

} // namespace sim
