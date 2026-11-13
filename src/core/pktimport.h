#pragma once

#include "core/topology.h"

#include <QStringList>

namespace sim {

struct PktImport {
    Result result;
    // Things in the file that could not be carried over (unsupported devices, features
    // or cables). The import still succeeds; these are shown to the user.
    QStringList warnings;
    QString packetTracerVersion;
};

// Builds a topology from the XML inside a Packet Tracer file: devices with their model,
// position, addresses, gateways, static routes, interface state, modules and cables.
// On failure `target` is left untouched.
PktImport importPacketTracerXml(const QByteArray &xml, Topology &target);
// Decodes a .pkt / .pka file and imports it.
PktImport importPacketTracerFile(const QByteArray &file, Topology &target);

} // namespace sim
