#include "core/pktdocument.h"

namespace sim {

bool PtLinkKey::operator==(const PtLinkKey &other) const
{
    return fromRef == other.fromRef && fromPort == other.fromPort && toRef == other.toRef && toPort == other.toPort;
}

namespace {

ptxml::Element *networkList(const ptxml::Element *root, QStringView list)
{
    const ptxml::Element *network = root ? root->child(u"NETWORK") : nullptr;
    return network ? network->child(list) : nullptr;
}

} // namespace

ptxml::Element *PktDocument::device(const QString &ref) const
{
    const ptxml::Element *devices = networkList(root.get(), u"DEVICES");
    if (!devices || ref.isEmpty())
        return nullptr;
    for (ptxml::Element *device : devices->all(u"DEVICE")) {
        const ptxml::Element *engine = device->child(u"ENGINE");
        if (engine && engine->textOf(u"SAVE_REF_ID") == ref)
            return device;
    }
    return nullptr;
}

ptxml::Element *PktDocument::link(const PtLinkKey &key) const
{
    const ptxml::Element *links = networkList(root.get(), u"LINKS");
    if (!links)
        return nullptr;
    for (ptxml::Element *link : links->all(u"LINK")) {
        const ptxml::Element *cable = link->child(u"CABLE");
        const auto ports = cable ? cable->all(u"PORT") : std::vector<ptxml::Element *>();
        if (ports.size() == 2
            && PtLinkKey{cable->textOf(u"FROM"), ports[0]->text.trimmed(), cable->textOf(u"TO"), ports[1]->text.trimmed()} == key)
            return link;
    }
    return nullptr;
}

std::unique_ptr<PktDocument> PktDocument::clone() const
{
    auto copy = std::make_unique<PktDocument>();
    copy->root = root ? root->clone() : nullptr;
    copy->majorVersion = majorVersion;
    copy->deviceRef = deviceRef;
    copy->linkKey = linkKey;
    copy->snapshot = snapshot;
    copy->linkSnapshot = linkSnapshot;
    return copy;
}

} // namespace sim
