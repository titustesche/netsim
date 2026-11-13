#pragma once

#include "core/topology.h"

#include <QJsonObject>

namespace sim {

constexpr int kFileVersion = 1;

// Configuration and layout only; runtime state (ARP, MAC tables, trace) is not saved.
QJsonObject toJson(const Topology &topology);

// Replaces the contents of `target`. On failure `target` is left exactly as it was.
Result fromJson(const QJsonObject &json, Topology &target);

} // namespace sim
