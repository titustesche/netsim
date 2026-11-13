#include "core/switch.h"

namespace sim {

Switch::Switch(Topology &topology, int id, const DeviceModel &model) : Device(topology, id, model), m_bridge(*this)
{
    createModelPorts(true, true);
}

void Switch::linkStateChanged(Interface &iface)
{
    if (!iface.isUp())
        m_bridge.forget(iface);
}

Hub::Hub(Topology &topology, int id, const DeviceModel &model) : Device(topology, id, model)
{
    createModelPorts(true, true);
}

void Hub::receive(Interface &in, const EthernetFrame &frame)
{
    traceEvent(&in, TraceAction::Received, frame);
    for (const auto &port : interfaces()) {
        if (port.get() != &in && port->isUp())
            send(*port, frame, TraceAction::Flooded);
    }
}

} // namespace sim
