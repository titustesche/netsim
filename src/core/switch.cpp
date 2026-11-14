#include "core/switch.h"

#include "core/topology.h"

namespace sim {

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

AccessPoint::AccessPoint(Topology &topology, int id, const DeviceModel &model) : Device(topology, id, model), m_bridge(*this)
{
    createModelPorts(true, false); // the wired uplink is cabled like a computer
    // The radio: one internal port per associated computer.
    for (int n = 1; n <= kRadioPorts; ++n) {
        Interface &radio = addInterface(QString("Wireless0/%1").arg(n), true);
        radio.media = PortMedia::Wireless;
        radio.internal = true;
    }
}

void AccessPoint::setWireless(const QString &newSsid, const QString &key)
{
    ssid = newSsid.trimmed();
    wirelessKey = key;
    topology().notifyChanged();
}

void AccessPoint::setRange(double newRange)
{
    range = qBound(20.0, newRange, 5000.0);
    topology().notifyChanged();
}

void AccessPoint::setRadioEnabled(bool enabled)
{
    radioEnabled = enabled;
    topology().notifyChanged();
}

Interface *AccessPoint::freeRadioPort() const
{
    for (const auto &iface : interfaces()) {
        if (iface->media == PortMedia::Wireless && !iface->link)
            return iface.get();
    }
    return nullptr;
}

int AccessPoint::clientCount() const
{
    int count = 0;
    for (const auto &iface : interfaces())
        count += iface->media == PortMedia::Wireless && iface->link != nullptr;
    return count;
}

void AccessPoint::linkStateChanged(Interface &iface)
{
    if (!iface.isUp())
        m_bridge.forget(iface);
}

} // namespace sim
