#include "core/addresses.h"

#include <QStringList>

namespace sim {

QString MacAddress::toString() const
{
    QStringList parts;
    for (int shift = 40; shift >= 0; shift -= 8)
        parts << QString("%1").arg((m_value >> shift) & 0xFF, 2, 16, QChar('0')).toUpper();
    return parts.join(':');
}

QString MacAddress::toCiscoString() const
{
    QStringList parts;
    for (int shift = 32; shift >= 0; shift -= 16)
        parts << QString("%1").arg((m_value >> shift) & 0xFFFF, 4, 16, QChar('0'));
    return parts.join('.');
}

std::optional<Ipv4Address> Ipv4Address::parse(const QString &text)
{
    const QStringList parts = text.trimmed().split('.');
    if (parts.size() != 4)
        return std::nullopt;
    quint32 value = 0;
    for (const QString &part : parts) {
        if (part.isEmpty() || part.size() > 3)
            return std::nullopt;
        for (QChar c : part) {
            if (c < QChar('0') || c > QChar('9'))
                return std::nullopt;
        }
        const int octet = part.toInt();
        if (octet > 255)
            return std::nullopt;
        value = (value << 8) | quint32(octet);
    }
    return Ipv4Address(value);
}

QString Ipv4Address::toString() const
{
    return QString("%1.%2.%3.%4")
        .arg((m_value >> 24) & 0xFF)
        .arg((m_value >> 16) & 0xFF)
        .arg((m_value >> 8) & 0xFF)
        .arg(m_value & 0xFF);
}

Ipv4Address Ipv4Network::maskForPrefix(int prefix)
{
    if (prefix <= 0)
        return Ipv4Address(0);
    if (prefix >= 32)
        return Ipv4Address(0xFFFFFFFFu);
    return Ipv4Address(~((1u << (32 - prefix)) - 1));
}

Ipv4Network::Ipv4Network(Ipv4Address anyAddressInside, int prefix)
    : m_prefix(qBound(0, prefix, 32))
{
    m_address = Ipv4Address(anyAddressInside.value() & maskForPrefix(m_prefix).value());
}

std::optional<int> Ipv4Network::prefixFromMask(Ipv4Address mask)
{
    for (int prefix = 0; prefix <= 32; ++prefix) {
        if (maskForPrefix(prefix) == mask)
            return prefix;
    }
    return std::nullopt;
}

std::optional<int> Ipv4Network::parsePrefixOrMask(const QString &text)
{
    QString t = text.trimmed();
    if (t.contains('.')) {
        const auto mask = Ipv4Address::parse(t);
        return mask ? prefixFromMask(*mask) : std::nullopt;
    }
    if (t.startsWith('/'))
        t.remove(0, 1);
    if (t.isEmpty() || t.size() > 2)
        return std::nullopt;
    for (QChar c : t) {
        if (c < QChar('0') || c > QChar('9'))
            return std::nullopt;
    }
    const int prefix = t.toInt();
    return prefix <= 32 ? std::optional<int>(prefix) : std::nullopt;
}

Ipv4Address Ipv4Network::broadcast() const
{
    return Ipv4Address(m_address.value() | ~mask().value());
}

Ipv4Address Ipv4Network::firstHost() const
{
    return m_prefix >= 31 ? m_address : Ipv4Address(m_address.value() + 1);
}

Ipv4Address Ipv4Network::lastHost() const
{
    return m_prefix >= 31 ? broadcast() : Ipv4Address(broadcast().value() - 1);
}

quint64 Ipv4Network::hostCount() const
{
    if (m_prefix == 32)
        return 1;
    if (m_prefix == 31)
        return 2;
    return (quint64(1) << (32 - m_prefix)) - 2;
}

bool Ipv4Network::contains(Ipv4Address address) const
{
    return (address.value() & mask().value()) == m_address.value();
}

bool Ipv4Network::overlaps(const Ipv4Network &other) const
{
    return contains(other.address()) || other.contains(m_address);
}

QString Ipv4Network::toString() const
{
    return QString("%1/%2").arg(m_address.toString()).arg(m_prefix);
}

Result validateHostAddress(Ipv4Address address, int prefix)
{
    if (prefix < 1 || prefix > 32)
        return Result::fail("Prefix length must be between 1 and 32");
    const quint32 firstOctet = address.value() >> 24;
    if (firstOctet == 0 || firstOctet == 127 || firstOctet >= 224)
        return Result::fail("Not a valid host address: reserved range");
    if (prefix < 31) {
        const Ipv4Network network(address, prefix);
        if (address == network.address())
            return Result::fail(QString("Address is the network address of %1").arg(network.toString()));
        if (address == network.broadcast())
            return Result::fail(QString("Address is the broadcast address of %1").arg(network.toString()));
    }
    return Result::success();
}

} // namespace sim
