#pragma once

#include "core/pktdocument.h"
#include "core/result.h"
#include "core/runningconfig.h"

#include <QByteArray>
#include <QStringList>
#include <memory>

namespace sim {

class Topology;

struct PktExport {
    Result result;
    QByteArray xml;     // the updated document, written as Packet Tracer writes it
    QStringList warnings;
    std::unique_ptr<PktDocument> document; // the updated copy; its snapshot is what was written (null when refused)
};

// Writes NetSim's edits into a copy of the document a Packet Tracer file was imported from. Each
// value NetSim owns is recomputed and written only where it differs from the snapshot taken at
// import (or at the previous save); everything else stays as it was. Cables are added, removed
// or retyped, deleted devices go with every element that names them.
// Fails, naming the devices, for devices placed in NetSim and for module changes on imported
// devices. `annotationCount` (NetSim's boxes and text notes) only adds a warning: Packet Tracer
// files do not get them.
PktExport exportPacketTracer(const Topology &topology, const PktDocument &source, int annotationCount = 0);

// A configuration line as compared with the file's: trimmed, whitespace collapsed, lower case
// (so "dot1Q" and "dot1q" are the same), VLAN lists and single-address exclusions in one spelling.
QString configKey(const QString &line);
// Patches a RUNNINGCONFIG element: owned lines in `before` but not in `after` are removed, new
// ones are written where the old ones were or next to related lines; lines NetSim does not own
// stay where they are. Lines of `before` the file does not have (spelled in a way configKey
// does not recognise) are added to `unmatched` ("interface X: line", or the line for globals).
void mergeRunningConfig(ptxml::Element &runningConfig, const std::vector<ConfigBlock> &before,
                        const std::vector<ConfigBlock> &after, QStringList *unmatched = nullptr);

} // namespace sim
