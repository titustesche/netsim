#pragma once

#include <QString>
#include <vector>

namespace sim {

// Packet Tracer's device and module layouts, learnt from Packet Tracer's own files by
// tools/pt/extract_catalog.py (Packet Tracer keeps its definitions in its binary). The data
// lives in ptcatalog_generated.cpp. A name nobody has seen in a file is empty.

struct PtPortLayout {
    QString name;   // module ports contain %1 where the slot label goes ("Serial%1/0")
    QString ptType; // PORT/TYPE, e.g. "eCopperFastEthernet"
};

struct PtSlotLayout {
    QString ptType; // SLOT/TYPE, e.g. "eInterfaceCard"
    QString label;  // the slot's number as it appears in port names: "0/0", "1"
};

struct PtModelLayout {
    QString id;                            // ENGINE/TYPE@model, e.g. "1841"
    QString ptType;                        // ENGINE/TYPE text, e.g. "Router"
    std::vector<PtPortLayout> builtIn;     // in document order of the MODULE tree
    std::vector<PtSlotLayout> moduleSlots; // removable slots, document order ("slots" is a Qt macro)
    std::vector<QString> defaultModules;   // per slot, "" if empty by default
    // Modules whose port names were seen in files fitted in this model; only their ports can be
    // named in it (a module's names are never borrowed from another model).
    std::vector<QString> verifiedModules;
    // Every built-in port name and every default module's port names were seen in this model.
    bool namesComplete = false;
    int evidenceVersion = 0; // highest Packet Tracer major version of the files the names come from
    // The template library holds a usable device of this model (design §2), so NetSim can create it.
    bool inLibrary = false;
};

struct PtModuleLayout {
    QString id;                     // MODULE/MODEL, e.g. "WIC-2T"
    QString ptType;                 // MODULE/TYPE, e.g. "eInterfaceCard"
    std::vector<PtPortLayout> ports;
    std::vector<QString> slotTypes; // slot types it has been seen in
    // Its PORTs are known: seen fitted with PORT elements, or with none in a library file or a
    // version 9 file. False for modules seen without PORTs only in older files or templates.
    bool portsKnown = false;
    // Some device in the template library carries this module, so NetSim can fit it.
    bool inLibrary = false;
};

const std::vector<PtModelLayout> &ptModelLayouts();
const std::vector<PtModuleLayout> &ptModuleLayouts();
const PtModelLayout *findPtModel(const QString &id);
const PtModuleLayout *findPtModule(const QString &id);

} // namespace sim
