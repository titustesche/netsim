#pragma once

#include "core/ptxml.h"

#include <QString>
#include <vector>

namespace sim {

// A Packet Tracer PORT element has no name; its name comes from where it sits in the device's
// ENGINE/MODULE tree.
struct PtPortRef {
    ptxml::Element *port = nullptr;
    QString name;   // empty when the layouts do not say
    QString ptType; // PORT/TYPE
    int slotIndex = -1; // index among the removable slots, -1 for a built-in port
};

// Walks ENGINE/MODULE in document order and names every PORT it can. Built-in and card ports are
// named from NetSim's catalog when the model is in it, else from the generated layouts. A card's
// ports are named only if that module is offered (verified) for this model. Unnamed ports get an
// empty name.
std::vector<PtPortRef> ptPortNames(ptxml::Element &engine);

// One entry per removable slot (document order): the module id fitted in the file, "" = empty.
std::vector<QString> ptFittedModules(const ptxml::Element &engine);
// The removable SLOT elements, in ptFittedModules order.
std::vector<const ptxml::Element *> ptRemovableSlots(const ptxml::Element &engine);

} // namespace sim
