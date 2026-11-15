#pragma once

#include "core/ptxml.h"

#include <QHash>
#include <QString>
#include <memory>

namespace sim {

// A cable's identity in a Packet Tracer file: LINK/CABLE FROM, its PORT, TO, its PORT.
struct PtLinkKey {
    QString fromRef, fromPort, toRef, toPort;
    bool operator==(const PtLinkKey &other) const;
    bool operator!=(const PtLinkKey &other) const { return !(*this == other); }
};

// The values NetSim owns in a device and a cable, as imported (filled in by the writer's task).
struct OwnedState {};
struct OwnedLink {};

// A Packet Tracer file NetSim opened: the whole decoded document, kept so that saving can
// write NetSim's edits into it and leave everything else as it was, and the mapping from
// NetSim's devices and cables to their elements.
class PktDocument {
public:
    std::unique_ptr<ptxml::Element> root;
    int majorVersion = 0;               // from VERSION ("9.0.1.0858" -> 9)
    QHash<int, QString> deviceRef;      // NetSim device id -> SAVE_REF_ID
    QHash<int, PtLinkKey> linkKey;      // NetSim link id -> LINK identity
    QHash<int, OwnedState> snapshot;    // NetSim device id -> owned values as imported
    QHash<int, OwnedLink> linkSnapshot; // NetSim link id -> owned cable values as imported

    // The DEVICE whose ENGINE/SAVE_REF_ID is `ref`, or null.
    ptxml::Element *device(const QString &ref) const;
    // The LINK with that identity, or null.
    ptxml::Element *link(const PtLinkKey &key) const;
    std::unique_ptr<PktDocument> clone() const;
};

} // namespace sim
