#pragma once

#include "core/addresses.h"

#include <optional>
#include <variant>

namespace sim {

struct IcmpMessage {
    enum Type { EchoRequest, EchoReply, TimeExceeded, DestinationUnreachable };
    Type type = EchoRequest;
    quint16 id = 0;
    quint16 sequence = 0;
    // For error messages: identifies the packet that caused the error.
    Ipv4Address origSrc;
    Ipv4Address origDst;
    quint16 origId = 0;
    quint16 origSequence = 0;

    bool isError() const { return type == TimeExceeded || type == DestinationUnreachable; }
};

// DHCP message (carried in UDP, client port 68, server port 67).
struct DhcpMessage {
    enum Type { Discover, Offer, Request, Ack, Nak, Release };
    Type type = Discover;
    quint32 transactionId = 0;
    MacAddress clientMac;
    Ipv4Address yourAddress;      // offered / assigned
    int prefix = 0;
    Ipv4Address gateway;
    Ipv4Address dnsServer;
    Ipv4Address serverAddress;    // which server the client chose / who is answering
    Ipv4Address requestedAddress; // in a Request
    Ipv4Address relayAddress;     // giaddr: set by a relay agent to its interface address

    bool fromClient() const { return type == Discover || type == Request || type == Release; }
};
constexpr quint16 kDhcpServerPort = 67;
constexpr quint16 kDhcpClientPort = 68;

struct Ipv4Packet {
    enum Protocol { Icmp, Udp };
    Ipv4Address src;
    Ipv4Address dst;
    int ttl = 64;
    quint16 id = 0;
    Protocol protocol = Icmp;
    IcmpMessage icmp; // when protocol == Icmp
    // UDP
    quint16 srcPort = 0;
    quint16 dstPort = 0;
    std::optional<DhcpMessage> dhcp;

    bool isLimitedBroadcast() const { return dst.value() == 0xFFFFFFFFu; }
};

struct ArpPacket {
    enum Op { Request, Reply };
    Op op = Request;
    MacAddress senderMac;
    Ipv4Address senderIp;
    MacAddress targetMac;
    Ipv4Address targetIp;
};

struct EthernetFrame {
    MacAddress src;
    MacAddress dst;
    std::optional<quint16> vlan; // reserved for 802.1Q; always empty in v0.1
    std::variant<ArpPacket, Ipv4Packet> payload;

    bool isArp() const { return std::holds_alternative<ArpPacket>(payload); }
    const ArpPacket *arp() const { return std::get_if<ArpPacket>(&payload); }
    const Ipv4Packet *ip() const { return std::get_if<Ipv4Packet>(&payload); }
};

enum class PacketKind { Arp, IcmpEcho, IcmpError, Dhcp };
PacketKind kindOf(const EthernetFrame &frame);
QString icmpTypeName(IcmpMessage::Type type);
QString dhcpTypeName(DhcpMessage::Type type);
// One-line human readable description, e.g. "ICMP Echo Request 10.0.0.1 → 10.0.0.2 ttl=128 seq=1".
QString summary(const EthernetFrame &frame);

} // namespace sim
