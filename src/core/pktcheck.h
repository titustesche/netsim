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

// Empties or resets the §1.3 strip list in place; elements a file lacks are not created.
void ptStripPersonalData(ptxml::Element &root);

} // namespace sim
