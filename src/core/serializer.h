#pragma once

#include "core/topology.h"

#include <QJsonObject>

namespace sim {

// Version 2 adds device models, modules and cable types; version 1 files still load.
constexpr int kFileVersion = 2;

// Configuration and layout only; runtime state (ARP, MAC tables, trace) is not saved.
QJsonObject toJson(const Topology &topology);

// Replaces the contents of `target`. On failure `target` is left exactly as it was.
Result fromJson(const QJsonObject &json, Topology &target);

} // namespace sim
