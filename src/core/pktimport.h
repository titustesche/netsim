#pragma once

#include "core/pktdocument.h"
#include "core/topology.h"

#include <QStringList>
#include <optional>

namespace sim {

struct PktImport {
    Result result;
    // Things in the file NetSim keeps but does not simulate (devices, modules, features,
    // cables) or could not carry over. The import still succeeds; these are shown to the user.
    QStringList warnings;
    QString packetTracerVersion;
    // The file itself and where each NetSim device and cable is in it; null on failure.
    std::unique_ptr<PktDocument> document;
};

// Builds a topology from the XML inside a Packet Tracer file: devices with their model,
// position, addresses, gateways, static routes, interface state, modules and cables. What
// NetSim does not simulate is kept: devices as placeholders, cables as placeholder cables,
// ports as ports of Other media, configuration lines as extraConfig. The document itself is
// returned with the import. On failure `target` is left untouched.
PktImport importPacketTracerXml(const QByteArray &xml, Topology &target);
// Decodes a .pkt / .pka file and imports it.
PktImport importPacketTracerFile(const QByteArray &file, Topology &target);
// Imports one DEVICE element alone, as importPacketTracerXml would inside a version `majorVersion`
// file: what NetSim owns of it, or nullopt when it would import as a placeholder (or not at all).
std::optional<OwnedState> snapshotPtDevice(ptxml::Element &device, int majorVersion = 9);

} // namespace sim
