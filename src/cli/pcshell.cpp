#include "cli/pcshell.h"

#include <QStringList>

namespace sim {

static QString ms(Time rtt)
{
    return rtt < kMs ? QString("<1ms") : QString("=%1ms").arg(rtt / kMs);
}

PcShell::PcShell(Pc &pc) : m_pc(pc), m_owner(pc.sim().newOwner()) {}
PcShell::~PcShell()
{
    m_pc.sim().cancelOwner(m_owner);
}

void PcShell::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    stateChanged();
}

void PcShell::execute(const QString &line)
{
    if (m_busy)
        return;
    const QStringList words = line.simplified().split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return;
    const QString command = words[0].toLower();

    if (command == "ping" || command == "tracert") {
        if (words.size() != 2) {
            out(QString("Usage: %1 target_address\n").arg(command));
            return;
        }
        if (!Ipv4Address::parse(words[1])) {
            if (command == "ping")
                out(QString("Ping request could not find host %1. Please check the name and try again.\n").arg(words[1]));
            else
                out(QString("Unable to resolve target system name %1.\n").arg(words[1]));
            return;
        }
        if (command == "ping")
            ping(words[1]);
        else
            tracert(words[1]);
    } else if (command == "ipconfig") {
        const QString option = words.value(1).toLower();
        if (words.size() == 1) {
            ipconfig();
        } else if (words.size() == 2 && option == "/all") {
            ipconfig(true);
        } else if (words.size() == 2 && (option == "/release" || option == "/renew")) {
            if (!m_pc.dhcpEnabled()) {
                out("The operation failed as no adapter is in the state permissible for this operation.\n"
                    "This PC uses a static address. Switch it to DHCP in the Config tab.\n");
            } else if (option == "/release") {
                // The address is given up once the server has been told.
                m_pc.releaseDhcp();
                setBusy(true);
                m_pc.sim().schedule(DhcpClient::kReleaseDelay, m_owner, [this] {
                    ipconfig();
                    setBusy(false);
                });
            } else {
                renew();
            }
        } else {
            out("Usage: ipconfig [/all | /release | /renew]\n");
        }
    } else if (command == "arp") {
        if (words.size() == 2 && words[1].toLower() == "-a")
            arp();
        else
            out("Usage: arp -a\n");
    } else if (command == "cls" || command == "clear") {
        if (onClear)
            onClear();
    } else if (command == "help" || command == "?") {
        out("Available commands:\n"
            "  ping <address>      Send echo requests to a host\n"
            "  tracert <address>   Trace the route to a host\n"
            "  ipconfig            Show this PC's IP configuration\n"
            "  ipconfig /all       ... with the DHCP and DNS servers\n"
            "  ipconfig /release   Give the DHCP address back\n"
            "  ipconfig /renew     Ask the DHCP server for an address\n"
            "  arp -a              Show the ARP cache\n"
            "  cls                 Clear the screen\n");
    } else {
        out(QString("'%1' is not recognized as an internal or external command.\n").arg(words[0]));
    }
}

// Why this PC cannot send to `target` at all, or "" if it can. Real Windows only says
// "General failure"; naming the cause is the point of a teaching tool.
QString PcShell::sendFailureReason(Ipv4Address target) const
{
    const Interface &nic = m_pc.nic();
    if (!nic.hasAddress)
        return "This PC has no IP address. Set one in the Config tab.";
    if (!nic.network().contains(target) && !m_pc.hasGateway) {
        return QString("%1 is outside this PC's subnet %2 and the PC has no default gateway.\n"
                       "Set the gateway to the router's address in this subnet (Config tab).")
            .arg(target.toString(), nic.network().toString());
    }
    return {};
}

void PcShell::ping(const QString &target)
{
    const Ipv4Address address = *Ipv4Address::parse(target);
    const QString name = address.toString();
    out(QString("\nPinging %1 with 32 bytes of data:\n\n").arg(name));

    // Destroying the previous (finished) process here, not in its own callback.
    m_ping = std::make_unique<PingProcess>(ipHostOf(m_pc), address, 4, kProbeTimeout, kSec);
    m_ping->onProbe = [this](const ProbeResult &r) {
        switch (r.status) {
        case ProbeResult::Reply:
            out(QString("Reply from %1: bytes=32 time%2 TTL=%3\n").arg(r.from.toString(), ms(r.rtt)).arg(r.ttl));
            break;
        case ProbeResult::Timeout:
            out("Request timed out.\n");
            break;
        case ProbeResult::Unreachable:
            out(QString("Reply from %1: Destination host unreachable.\n").arg(r.from.toString()));
            break;
        case ProbeResult::TtlExpired:
            out(QString("Reply from %1: TTL expired in transit.\n").arg(r.from.toString()));
            break;
        case ProbeResult::SendFailed:
            out("PING: transmit failed. General failure.\n");
            break;
        }
    };
    m_ping->onFinished = [this, name](int sent, int received, Time min, Time max, Time avg) {
        const int lost = sent - received;
        out(QString("\nPing statistics for %1:\n"
                    "    Packets: Sent = %2, Received = %3, Lost = %4 (%5% loss),\n")
                .arg(name).arg(sent).arg(received).arg(lost).arg(sent ? lost * 100 / sent : 0));
        if (sent > 0 && received == 0) {
            const QString reason = sendFailureReason(*Ipv4Address::parse(name));
            if (!reason.isEmpty())
                out(reason + "\n");
        }
        if (received > 0) {
            out(QString("Approximate round trip times in milli-seconds:\n"
                        "    Minimum = %1ms, Maximum = %2ms, Average = %3ms\n")
                    .arg(min / kMs).arg(max / kMs).arg(avg / kMs));
        }
        out("\n");
        setBusy(false);
    };
    setBusy(true);
    m_ping->start();
}

void PcShell::tracert(const QString &target)
{
    const Ipv4Address address = *Ipv4Address::parse(target);
    out(QString("\nTracing route to %1 over a maximum of 30 hops:\n\n").arg(address.toString()));

    m_trace = std::make_unique<TracerouteProcess>(ipHostOf(m_pc), address);
    m_trace->onHop = [this, address](const TracerouteProcess::Hop &hop) {
        if (hop.probes.front().status == ProbeResult::SendFailed) {
            out("Transmit error: General failure.\n");
            const QString reason = sendFailureReason(address);
            if (!reason.isEmpty())
                out(reason + "\n");
            return;
        }
        QString line = QString("%1").arg(hop.ttl, 3);
        Ipv4Address from;
        bool answered = false, unreachable = false;
        for (const ProbeResult &probe : hop.probes) {
            if (probe.status == ProbeResult::Timeout) {
                line += "     *   ";
            } else {
                const QString time = probe.rtt < kMs ? QString("<1 ms") : QString("%1 ms").arg(probe.rtt / kMs);
                line += QString("%1").arg(time, 8) + " ";
                from = probe.from;
                answered = true;
                unreachable = unreachable || probe.status == ProbeResult::Unreachable;
            }
        }
        if (!answered)
            line += "  Request timed out.";
        else if (unreachable)
            line += QString("  %1  reports: Destination net unreachable.").arg(from.toString());
        else
            line += "  " + from.toString();
        out(line + "\n");
    };
    m_trace->onFinished = [this](bool) {
        out("\nTrace complete.\n\n");
        setBusy(false);
    };
    setBusy(true);
    m_trace->start();
}

void PcShell::interrupt()
{
    if (!m_busy)
        return;
    out("Control-C\n^C\n");
    if (m_ping && !m_ping->finished()) {
        m_ping->cancel(); // prints the statistics and clears busy
    } else if (m_trace && !m_trace->finished()) {
        m_trace->onFinished = nullptr;
        m_trace->cancel();
        setBusy(false);
    } else {
        m_pc.sim().cancelOwner(m_owner); // waiting for DHCP; the client itself carries on
        setBusy(false);
    }
}

void PcShell::renew()
{
    m_pc.renewDhcp();
    setBusy(true);
    waitForDhcp();
}

void PcShell::waitForDhcp()
{
    const DhcpClient::State state = m_pc.dhcp().state();
    if (state == DhcpClient::Discovering || state == DhcpClient::Requesting) {
        m_pc.sim().schedule(100 * kMs, m_owner, [this] { waitForDhcp(); });
        return;
    }
    if (state == DhcpClient::Failed)
        out("An error occurred while renewing the interface: unable to contact your DHCP server. Request has timed out.\n");
    else if (state == DhcpClient::Idle)
        out("An error occurred while renewing the interface: the network cable is unplugged.\n");
    ipconfig();
    setBusy(false);
}

void PcShell::ipconfig(bool all)
{
    const Interface &nic = m_pc.nic();
    const DhcpClient &dhcp = m_pc.dhcp();
    const auto shown = [](Ipv4Address a) { return a.isNull() ? QString() : a.toString(); };
    QString text = QString("\n%1 Connection:\n\n").arg(nic.name);
    if (all) {
        text += QString("   Physical Address. . . . . . . . : %1\n"
                        "   DHCP Enabled. . . . . . . . . . : %2\n")
                    .arg(nic.mac.toString(), m_pc.dhcpEnabled() ? "Yes" : "No");
    } else {
        text += QString("   Physical Address. . . . . . . . : %1\n").arg(nic.mac.toString());
    }
    if (dhcp.state() == DhcpClient::Failed)
        text += QString("   Autoconfiguration IPv4 Address. : %1\n").arg(nic.address.toString());
    else
        text += QString("   IPv4 Address. . . . . . . . . . : %1\n").arg(nic.hasAddress ? nic.address.toString() : QString());
    text += QString("   Subnet Mask . . . . . . . . . . : %1\n"
                    "   Default Gateway . . . . . . . . : %2\n")
                .arg(nic.hasAddress ? nic.network().mask().toString() : QString(),
                     m_pc.hasGateway ? m_pc.gateway.toString() : QString());
    if (all) {
        text += QString("   DHCP Server . . . . . . . . . . : %1\n"
                        "   DNS Servers . . . . . . . . . . : %2\n")
                    .arg(shown(dhcp.server()), shown(dhcp.dnsServer()));
    }
    if (dhcp.state() == DhcpClient::Failed)
        text += "\nNo DHCP server answered, so the PC gave itself a 169.254.x.x address.\n";
    out(text + "\n");
}

void PcShell::arp()
{
    const auto entries = m_pc.ip().arpTable();
    if (entries.empty()) {
        out("No ARP Entries Found.\n");
        return;
    }
    QString text = "  Internet Address      Physical Address      Type\n";
    for (const auto &entry : entries) {
        text += QString("  %1%2dynamic\n")
                    .arg(entry.ip.toString(), -22)
                    .arg(entry.mac.toString().toLower().replace(':', '-'), -22);
    }
    out(text);
}

} // namespace sim
