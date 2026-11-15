#include "core/placeholder.h"

namespace sim {

PlaceholderDevice::PlaceholderDevice(Topology &topology, int id, const QString &type, const QString &model)
    : Device(topology, id, placeholderModel()), ptType(type), ptModel(model)
{
}

Interface &PlaceholderDevice::addPort(const QString &name, const QString &type)
{
    return addOtherPort(name, type);
}

void PlaceholderDevice::receive(Interface &in, const EthernetFrame &frame)
{
    traceEvent(&in, TraceAction::Dropped, frame, "not simulated yet");
}

} // namespace sim
