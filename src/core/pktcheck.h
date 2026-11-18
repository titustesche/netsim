#pragma once

#include "core/ptxml.h"

#include <QStringList>

namespace sim {

// Privacy gate for Packet Tracer template files (design §1.3). One line per problem,
// "<element path>: <what>" (Element::path()); empty = clean. `privateStrings` are matched
// case-insensitively in every text and attribute.
QStringList ptPrivacyProblems(const ptxml::Element &root, const QStringList &privateStrings = {});

// Lines of the file the environment variable NETSIM_PRIVATE_STRINGS names (trimmed; blank lines and
// lines starting with # skipped); empty when unset or unreadable.
QStringList ptPrivateStrings();

// Whether a Packet Tracer document agrees with itself (design §10, research §3.5): unique save
// references and device addresses, cables that name existing devices, ports and memory addresses,
// physical places that resolve and match their NODEs and containers, clusters, external port
// contexts, license serial numbers, geographic lines and DHCP port names. One plain sentence per
// problem (no XML names; devices by their ENGINE/NAME); empty = consistent. Checks that need
// something the file lacks are skipped.
QStringList ptConsistencyProblems(const ptxml::Element &root);

// Empties or resets the §1.3 strip list in place; elements a file lacks are not created.
void ptStripPersonalData(ptxml::Element &root);

} // namespace sim
