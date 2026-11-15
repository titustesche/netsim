#pragma once

#include "core/device.h"

namespace sim {

// A Packet Tracer device NetSim keeps but does not simulate yet (a cloud, an IoT thing, a
// phone, a firewall, ...). It keeps its type, model and named ports so that nothing of a
// Packet Tracer file is lost; it can be renamed, moved and deleted, and its ports carry
// placeholder cables only. Frames never reach it.
class PlaceholderDevice : public Device {
public:
    PlaceholderDevice(Topology &topology, int id, const QString &ptType = {}, const QString &ptModel = {});

    QString ptType;  // Packet Tracer's ENGINE/TYPE, e.g. "Cloud"
    QString ptModel; // Packet Tracer's model, e.g. "Cloud-PT"

    // A port of Other media with Packet Tracer's PORT/TYPE.
    Interface &addPort(const QString &name, const QString &ptType);

    void receive(Interface &in, const EthernetFrame &frame) override;
};

} // namespace sim
