#pragma once

#include "core/pc.h"
#include "core/processes.h"
#include "core/router.h"
#include "core/switch.h"
#include "core/topology.h"

#include <QtTest>

namespace testutil {

using namespace sim;

inline Ipv4Address ip(const char *s) { return *Ipv4Address::parse(QString::fromLatin1(s)); }

inline Pc *addPc(Topology &t, const char *address, int prefix, const char *gateway = nullptr)
{
    Pc *pc = static_cast<Pc *>(t.addDevice(DeviceKind::Pc));
    if (address)
        pc->setAddress(ip(address), prefix);
    if (gateway)
        pc->setGateway(ip(gateway));
    return pc;
}
inline Switch *addSwitch(Topology &t) { return static_cast<Switch *>(t.addDevice(DeviceKind::Switch)); }
inline Router *addRouter(Topology &t) { return static_cast<Router *>(t.addDevice(DeviceKind::Router)); }

inline Interface &port(Device *dev, int index) { return *dev->interfaces()[size_t(index)]; }

// Addresses a router port and brings it up.
inline void configure(Router *r, int index, const char *address, int prefix)
{
    Interface &iface = port(r, index);
    QVERIFY(r->setInterfaceAddress(iface, ip(address), prefix).ok);
    r->setAdminUp(iface, true);
}

inline void cable(Topology &t, Device *a, Device *b)
{
    QVERIFY(t.connect(*a->firstFreeInterface(), *b->firstFreeInterface()).ok);
}

inline Ipv4Packet echoRequest(const char *dst, int ttl = 128, quint16 id = 77, quint16 seq = 1)
{
    Ipv4Packet p;
    p.dst = ip(dst);
    p.ttl = ttl;
    p.icmp.type = IcmpMessage::EchoRequest;
    p.icmp.id = id;
    p.icmp.sequence = seq;
    return p;
}

inline int countTrace(Topology &t, TraceAction action, const QString &reason = {})
{
    int n = 0;
    for (const TraceEntry &e : t.sim().traceLog()) {
        if (e.action == action && (reason.isEmpty() || e.reason == reason))
            ++n;
    }
    return n;
}

inline bool hasDrop(Topology &t, const QString &reason) { return countTrace(t, TraceAction::Dropped, reason) > 0; }

// PC1 (10.0.1.10) - R1 - R2 - R3 - PC2 (10.0.4.10), four /24 subnets, static routes both ways.
struct ThreeRouterLab {
    Topology t;
    Pc *pc1, *pc2;
    Router *r1, *r2, *r3;

    ThreeRouterLab()
    {
        pc1 = addPc(t, "10.0.1.10", 24, "10.0.1.1");
        pc2 = addPc(t, "10.0.4.10", 24, "10.0.4.1");
        r1 = addRouter(t);
        r2 = addRouter(t);
        r3 = addRouter(t);
        configure(r1, 0, "10.0.1.1", 24);
        configure(r1, 1, "10.0.2.1", 24);
        configure(r2, 0, "10.0.2.2", 24);
        configure(r2, 1, "10.0.3.1", 24);
        configure(r3, 0, "10.0.3.2", 24);
        configure(r3, 1, "10.0.4.1", 24);
        t.connect(pc1->nic(), port(r1, 0));
        t.connect(port(r1, 1), port(r2, 0));
        t.connect(port(r2, 1), port(r3, 0));
        t.connect(port(r3, 1), pc2->nic());
        r1->addStaticRoute(Ipv4Network(ip("10.0.3.0"), 24), ip("10.0.2.2"));
        r1->addStaticRoute(Ipv4Network(ip("10.0.4.0"), 24), ip("10.0.2.2"));
        r2->addStaticRoute(Ipv4Network(ip("10.0.1.0"), 24), ip("10.0.2.1"));
        r2->addStaticRoute(Ipv4Network(ip("10.0.4.0"), 24), ip("10.0.3.2"));
        r3->addStaticRoute(Ipv4Network(ip("10.0.1.0"), 24), ip("10.0.3.1"));
        r3->addStaticRoute(Ipv4Network(ip("10.0.2.0"), 24), ip("10.0.3.1"));
    }
};

} // namespace testutil
