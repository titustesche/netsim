#pragma once

#include "core/pktdocument.h"
#include "core/result.h"

#include <QByteArray>
#include <QStringList>
#include <memory>

namespace sim {

class Topology;

struct PktExport {
    Result result;
    QByteArray xml;     // the updated document, written as Packet Tracer writes it
    QStringList warnings;
    std::unique_ptr<PktDocument> document; // the updated copy; its snapshot is what was written
};

// Writes NetSim's edits into a copy of the document a Packet Tracer file was imported from. Each
// value NetSim owns is recomputed and written only where it differs from the snapshot taken at
// import (or at the previous save); everything else stays as it was.
PktExport exportPacketTracer(const Topology &topology, const PktDocument &source);

} // namespace sim
