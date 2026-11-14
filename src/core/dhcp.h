#pragma once

#include "core/ipstack.h"

namespace sim {

struct DhcpPool {
    QString name;
    bool hasNetwork = false;
    Ipv4Network network;
    Ipv4Address defaultRouter; // null = none
    Ipv4Address dnsServer;     // null = none
};

struct DhcpBinding {
    Ipv4Address address;
    MacAddress mac;
    QString pool;
};

// DHCP server: hands out addresses from pools. Used by routers, layer 3 switches and
// the server device. The pool for a request is the one whose network contains the
// interface the request arrived on (or the relay agent's address).
class DhcpServer {
public:
    DhcpServer(Device &device, IpStack &ip);

    const std::vector<DhcpPool> &pools() const { return m_pools; }
    DhcpPool *pool(const QString &name);
    DhcpPool &addPool(const QString &name); // returns the existing pool if there is one
    bool removePool(const QString &name);
    Result setPoolNetwork(const QString &name, Ipv4Network network);
    Result setPoolRouter(const QString &name, std::optional<Ipv4Address> router);
    Result setPoolDns(const QString &name, std::optional<Ipv4Address> dns);

    struct Range {
        Ipv4Address low, high;
    };
    const std::vector<Range> &excluded() const { return m_excluded; }
    Result addExcluded(Ipv4Address low, Ipv4Address high);
    bool removeExcluded(Ipv4Address low, Ipv4Address high);

    const std::vector<DhcpBinding> &bindings() const { return m_bindings; }
    void clearBindings() { m_bindings.clear(); }

    // A DHCP message from a client: directly (`in` set, broadcast) or through a relay.
    void handle(Interface *in, const Ipv4Packet &packet);

private:
    const DhcpPool *poolFor(Ipv4Address anchor) const;
    std::optional<Ipv4Address> allocate(const DhcpPool &pool, MacAddress mac);
    void reply(Interface *in, const DhcpMessage &request, DhcpMessage answer);

    Device &m_device;
    IpStack &m_ip;
    std::vector<DhcpPool> m_pools;
    std::vector<Range> m_excluded;
    std::vector<DhcpBinding> m_bindings;
};

class Pc;

// DHCP client of a computer: Discover, Offer, Request, Ack. If nobody answers it gives
// up after three tries and takes a link-local 169.254.x.x address, as Windows does.
class DhcpClient {
public:
    enum State { Idle, Discovering, Requesting, Bound, Failed };
    static constexpr int kAttempts = 3;
    static constexpr Time kTimeout = 2 * kSec;
    static constexpr Time kReleaseDelay = kSec / 2;

    explicit DhcpClient(Pc &pc);
    ~DhcpClient();

    State state() const { return m_state; }
    Ipv4Address server() const { return m_server; }
    Ipv4Address dnsServer() const { return m_dns; }

    void start();   // (re)starts the exchange
    void release(); // tells the server, then gives the address up (shortly after) and goes idle
    void stop();    // goes idle without sending anything

private:
    void sendDiscover();
    void handle(const Ipv4Packet &packet);
    void fail();
    void setState(State state);
    Ipv4Packet makePacket(DhcpMessage message) const;

    Pc &m_pc;
    Simulator::OwnerId m_owner;
    State m_state = Idle;
    quint32 m_transaction = 0;
    int m_attempt = 0;
    Ipv4Address m_server, m_dns;
};

} // namespace sim
