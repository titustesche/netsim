#pragma once

#include "core/topology.h"

#include <QJsonObject>
#include <QStringList>

namespace sim {

// Version 2 adds device models, modules and cable types. Version 3 names Packet Tracer's
// models and modules and counts module slots as indexes; files of versions 1 and 2 are
// migrated when they load.
constexpr int kFileVersion = 3;

// Configuration and layout only; runtime state (ARP, MAC tables, trace) is not saved.
QJsonObject toJson(const Topology &topology);

// Rewrites a version 1 or 2 file as version 3: NetSim's former models and modules become their
// Packet Tracer equivalents, slot numbers become slot indexes, ports are renamed, and cables
// and settings that no longer fit are dropped. Each loss is reported in `warnings`
// ("<device> <port>: cable removed, <reason>"). Other input is returned unchanged.
QJsonObject migrateToV3(const QJsonObject &old, QStringList *warnings = nullptr);

// Replaces the contents of `target`. On failure `target` is left exactly as it was.
// What migrating an older file lost is appended to `warnings`.
Result fromJson(const QJsonObject &json, Topology &target, QStringList *warnings = nullptr);

} // namespace sim
