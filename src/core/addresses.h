#pragma once

#include "core/result.h"

#include <QHashFunctions>
#include <QString>
#include <optional>

namespace sim {

class MacAddress {
public:
    MacAddress() = default;
    explicit MacAddress(quint64 value) : m_value(value & 0xFFFFFFFFFFFFULL) {}

    static MacAddress broadcast() { return MacAddress(0xFFFFFFFFFFFFULL); }
    bool isBroadcast() const { return m_value == 0xFFFFFFFFFFFFULL; }
    quint64 value() const { return m_value; }

    QString toString() const;      // 00:D0:BA:00:00:01
    QString toCiscoString() const; // 00d0.ba00.0001

    friend bool operator==(MacAddress a, MacAddress b) { return a.m_value == b.m_value; }
    friend bool operator!=(MacAddress a, MacAddress b) { return a.m_value != b.m_value; }
    friend bool operator<(MacAddress a, MacAddress b) { return a.m_value < b.m_value; }

private:
    quint64 m_value = 0;
};

inline size_t qHash(MacAddress mac, size_t seed = 0) { return ::qHash(mac.value(), seed); }

class Ipv4Address {
public:
    Ipv4Address() = default;
    explicit Ipv4Address(quint32 value) : m_value(value) {}

    // Accepts exactly four decimal octets (0-255); surrounding whitespace is ignored.
    static std::optional<Ipv4Address> parse(const QString &text);

    quint32 value() const { return m_value; }
    bool isNull() const { return m_value == 0; }
    QString toString() const;

    friend bool operator==(Ipv4Address a, Ipv4Address b) { return a.m_value == b.m_value; }
    friend bool operator!=(Ipv4Address a, Ipv4Address b) { return a.m_value != b.m_value; }
    friend bool operator<(Ipv4Address a, Ipv4Address b) { return a.m_value < b.m_value; }

private:
    quint32 m_value = 0;
};

inline size_t qHash(Ipv4Address ip, size_t seed = 0) { return ::qHash(ip.value(), seed); }

class Ipv4Network {
public:
    Ipv4Network() = default;
    // Any address inside the network may be given; it is normalised to the network address.
    Ipv4Network(Ipv4Address anyAddressInside, int prefix);

    // nullopt when the mask is not a contiguous run of one-bits.
    static std::optional<int> prefixFromMask(Ipv4Address mask);
    // Accepts "/24", "24" or "255.255.255.0".
    static std::optional<int> parsePrefixOrMask(const QString &text);
    static Ipv4Address maskForPrefix(int prefix);

    Ipv4Address address() const { return m_address; }
    int prefix() const { return m_prefix; }
    Ipv4Address mask() const { return maskForPrefix(m_prefix); }
    Ipv4Address wildcard() const { return Ipv4Address(~mask().value()); }
    Ipv4Address broadcast() const;
    Ipv4Address firstHost() const;
    Ipv4Address lastHost() const;
    quint64 hostCount() const;

    bool contains(Ipv4Address address) const;
    bool overlaps(const Ipv4Network &other) const;
    QString toString() const; // 10.0.0.0/24

    friend bool operator==(const Ipv4Network &a, const Ipv4Network &b)
    {
        return a.m_address == b.m_address && a.m_prefix == b.m_prefix;
    }
    friend bool operator!=(const Ipv4Network &a, const Ipv4Network &b) { return !(a == b); }

private:
    Ipv4Address m_address;
    int m_prefix = 0;
};

// Whether `address` may be assigned to an interface with the given prefix length.
Result validateHostAddress(Ipv4Address address, int prefix);

} // namespace sim
