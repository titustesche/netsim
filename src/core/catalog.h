#pragma once

#include "core/ptcatalog.h"

#include <QString>
#include <optional>
#include <vector>

namespace sim {

// Placeholder: a Packet Tracer device NetSim keeps but does not simulate (a cloud, an IoT
// thing, a phone, ...). It has no catalog model and is never offered in the palette.
enum class DeviceKind { Pc, Switch, Router, Hub, MultilayerSwitch, AccessPoint, Placeholder };
// Other: a port NetSim keeps but does not simulate (a console port, a module NetSim cannot
// simulate, any port of a placeholder). It carries placeholder cables only, never traffic.
enum class PortMedia { Copper, Fiber, Serial, Wireless, Other };

QString portMediaName(PortMedia media); // "copper", "fibre", "serial", "wireless", "other"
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
    bool inPtLibrary = false; // a device in the template library carries it, so NetSim can fit it (design §8)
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
    bool inPtLibrary = false;              // the template library holds this model, so NetSim can create it (design §8)
    int slotCount() const { return int(moduleSlots.size()); }
};

const std::vector<DeviceModel> &deviceModels();
// The model every placeholder device shares: kind Placeholder, no ports, not in deviceModels().
const DeviceModel &placeholderModel();
const DeviceModel *findModel(const QString &id);
// Model used when only the kind is known (files written before models existed); null for
// placeholders.
const DeviceModel *defaultModel(DeviceKind kind);

const std::vector<ModuleSpec> &moduleSpecs();
const ModuleSpec *findModule(const QString &id);
// Modules the user may fit in a slot (index into model.moduleSlots); empty for SFP slots.
std::vector<const ModuleSpec *> modulesFor(const DeviceModel &model, int slotIndex);
// The modules the UI offers for a slot (design §8): modulesFor, restricted to those in the
// template library, as Packet Tracer offers only what it can create.
std::vector<const ModuleSpec *> offeredModulesFor(const DeviceModel &model, int slotIndex);
// Whether `module` may be in the slot: offered there, the slot's default module, or (in an SFP
// slot) a module Packet Tracer's files show fitted in this model.
bool moduleFits(const DeviceModel &model, int slotIndex, const ModuleSpec &module);

} // namespace sim
