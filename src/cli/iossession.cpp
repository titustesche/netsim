#include "cli/iossession.h"

#include "core/topology.h"

#include <QRegularExpression>

namespace sim {

static QString msec(Time rtt)
{
    return QString::number((rtt + kMs / 2) / kMs);
}

IosSession::IosSession(Device &device) : m_device(device)
{
    m_router = dynamic_cast<Router *>(&device);
    m_mls = dynamic_cast<MultilayerSwitch *>(&device);
    if (device.kind() == DeviceKind::Switch)
        m_switch = static_cast<Switch *>(&device);
    buildTrees();
}

IosSession::~IosSession() = default;

QString IosSession::prompt() const
{
    switch (m_mode) {
    case Mode::UserExec: return m_device.hostname + ">";
    case Mode::PrivExec: return m_device.hostname + "#";
    case Mode::Config: return m_device.hostname + "(config)#";
    case Mode::ConfigIf: return m_device.hostname + "(config-if)#";
    }
    return {};
}

const std::vector<CommandSpec> &IosSession::tree(Mode mode) const
{
    switch (mode) {
    case Mode::UserExec: return m_user;
    case Mode::PrivExec: return m_priv;
    case Mode::Config: return m_config;
    case Mode::ConfigIf: return m_configIf;
    }
    return m_user;
}

void IosSession::setMode(Mode mode)
{
    m_mode = mode;
    if (mode != Mode::ConfigIf)
        m_interface = nullptr;
    stateChanged();
}

void IosSession::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    stateChanged();
}

void IosSession::addExecCommands(std::vector<CommandSpec> &specs, bool privileged)
{
    specs.push_back({"ping <ip>", "Send echo messages", [this](const QStringList &a) { ping(a[0]); }});
    specs.push_back({"traceroute <ip>", "Trace route to destination", [this](const QStringList &a) { traceroute(a[0]); }});
    specs.push_back({"show ip interface brief", "Brief summary of IP status and configuration",
                     [this](const QStringList &) { showIpInterfaceBrief(); }});
    specs.push_back({"show interfaces", "Interface status and configuration",
                     [this](const QStringList &) { showInterfaces(); }});
    if (m_router) {
        specs.push_back({"show ip route", "IP routing table", [this](const QStringList &) { showIpRoute(); }});
        specs.push_back({"show arp", "ARP table", [this](const QStringList &) { showArp(); }});
    }
    if (hasMacTable()) {
        specs.push_back({"show mac address-table", "MAC forwarding table",
                         [this](const QStringList &) { showMacTable(); }});
    }
    if (!privileged)
        return;
    specs.push_back({"show running-config", "Current operating configuration",
                     [this](const QStringList &) { showRunningConfig(); }});
    if (m_router) {
        specs.push_back({"clear arp-cache", "Delete all ARP table entries",
                         [this](const QStringList &) { m_router->ip().clearArp(); }});
    }
    if (hasMacTable()) {
        specs.push_back({"clear mac address-table", "Delete all MAC table entries", [this](const QStringList &) {
                             if (m_switch)
                                 m_switch->clearMacTable();
                             else
                                 m_mls->bridge().clear();
                         }});
    }
}

void IosSession::buildTrees()
{
    // ---- user EXEC ----
    m_user.push_back({"enable", "Turn on privileged commands", [this](const QStringList &) { setMode(Mode::PrivExec); }});
    m_user.push_back({"exit", "Exit from the EXEC", [](const QStringList &) {}});
    addExecCommands(m_user, false);

    // ---- privileged EXEC ----
    m_priv.push_back({"configure terminal", "Configure from the terminal", [this](const QStringList &) {
                          out("Enter configuration commands, one per line.  End with CNTL/Z.\n");
                          setMode(Mode::Config);
                      }});
    m_priv.push_back({"disable", "Turn off privileged commands", [this](const QStringList &) { setMode(Mode::UserExec); }});
    m_priv.push_back({"exit", "Exit from the EXEC", [this](const QStringList &) { setMode(Mode::UserExec); }});
    m_priv.push_back({"enable", "Turn on privileged commands", [](const QStringList &) {}});
    addExecCommands(m_priv, true);

    // ---- configuration modes share these ----
    const auto addCommon = [this](std::vector<CommandSpec> &specs) {
        specs.push_back({"interface <interface>", "Select an interface to configure",
                         [this](const QStringList &a) { enterInterface(a[0]); }});
        specs.push_back({"do <text...>", "Run an EXEC command",
                         [this](const QStringList &a) { run(Mode::PrivExec, a[0], prompt().size() + 3); }});
        specs.push_back({"end", "Exit from configure mode", [this](const QStringList &) { setMode(Mode::PrivExec); }});
    };

    // ---- global configuration ----
    m_config.push_back({"hostname <word>", "Set system's network name", [this](const QStringList &a) {
                            static const QRegularExpression valid("^[A-Za-z][A-Za-z0-9_-]{0,62}$");
                            if (!valid.match(a[0]).hasMatch()) {
                                out("% Invalid hostname\n");
                                return;
                            }
                            m_device.hostname = a[0];
                            m_device.topology().notifyChanged();
                            stateChanged();
                        }});
    if (m_router) {
        m_config.push_back({"ip route <ip> <mask> <ip>", "Establish a static route",
                            [this](const QStringList &a) { ipRoute(a, false); }});
        m_config.push_back({"no ip route <ip> <mask> <ip>", "Remove a static route",
                            [this](const QStringList &a) { ipRoute(a, true); }});
    }
    if (m_mls) {
        m_config.push_back({"ip routing", "Enable IP routing", [this](const QStringList &) { m_mls->setIpRouting(true); }});
        m_config.push_back({"no ip routing", "Disable IP routing", [this](const QStringList &) { m_mls->setIpRouting(false); }});
    }
    m_config.push_back({"exit", "Exit from configure mode", [this](const QStringList &) { setMode(Mode::PrivExec); }});
    addCommon(m_config);

    // ---- interface configuration ----
    if (m_router) {
        m_configIf.push_back({"ip address <ip> <mask>", "Set the IP address of the interface",
                              [this](const QStringList &a) { ipAddress(a[0], a[1]); }});
        m_configIf.push_back({"no ip address", "Remove the IP address", [this](const QStringList &) {
                                  m_router->clearInterfaceAddress(*m_interface);
                              }});
    }
    if (m_mls) {
        m_configIf.push_back({"switchport", "Make this a layer 2 port", [this](const QStringList &) {
                                  m_mls->setSwitchport(*m_interface, true);
                              }});
        m_configIf.push_back({"no switchport", "Make this a routed (layer 3) port", [this](const QStringList &) {
                                  m_mls->setSwitchport(*m_interface, false);
                              }});
    }
    if (m_router && !m_mls) {
        m_configIf.push_back({"clock rate <word>", "Serial clock rate in bits per second", [this](const QStringList &a) {
                                  bool ok = false;
                                  const uint rate = a[0].toUInt(&ok);
                                  if (m_interface->media != PortMedia::Serial) {
                                      out("%Error: This command applies only to serial interfaces\n");
                                  } else if (!ok || rate < 300 || rate > 4000000) {
                                      out("%Error: Unknown clock rate\n");
                                  } else {
                                      m_interface->clockRate = rate;
                                      m_device.topology().notifyChanged();
                                  }
                              }});
    }
    m_configIf.push_back({"shutdown", "Shutdown the selected interface", [this](const QStringList &) { setShutdown(true); }});
    m_configIf.push_back({"no shutdown", "Enable the selected interface", [this](const QStringList &) { setShutdown(false); }});
    m_configIf.push_back({"description <text...>", "Interface specific description", [this](const QStringList &a) {
                              m_interface->description = a[0];
                              m_device.topology().notifyChanged();
                          }});
    m_configIf.push_back({"no description", "Remove the description", [this](const QStringList &) {
                              m_interface->description.clear();
                              m_device.topology().notifyChanged();
                          }});
    m_configIf.push_back({"exit", "Exit from interface configuration mode", [this](const QStringList &) { setMode(Mode::Config); }});
    addCommon(m_configIf);
}

void IosSession::execute(const QString &line)
{
    if (m_busy)
        return;
    if (line.trimmed().isEmpty())
        return;
    if (line.trimmed().endsWith('?')) {
        const QString before = line.left(line.lastIndexOf('?'));
        QStringList help = helpFor(tree(m_mode), before);
        // Global configuration commands are also accepted in interface mode.
        if (m_mode == Mode::ConfigIf && before.trimmed().isEmpty()) {
            for (const QString &extra : helpFor(m_config, before)) {
                if (!help.contains(extra) && !extra.contains("<cr>"))
                    help << extra;
            }
            help.sort(Qt::CaseInsensitive);
        }
        out(help.join('\n') + "\n");
        return;
    }
    run(m_mode, line, prompt().size());
}

bool IosSession::run(Mode mode, const QString &line, int promptOffset, bool quiet)
{
    const MatchResult match = matchCommand(tree(mode), line);
    switch (match.status) {
    case MatchResult::Ok:
        match.spec->run(match.args);
        return true;
    case MatchResult::Incomplete:
        if (!quiet)
            out("% Incomplete command.\n");
        return false;
    case MatchResult::Ambiguous:
        if (!quiet)
            out(QString("% Ambiguous command:  \"%1\"\n").arg(line.trimmed()));
        return false;
    case MatchResult::Invalid:
        break;
    }
    // A global configuration command typed in interface mode leaves interface mode, as on IOS.
    if (mode == Mode::ConfigIf && matchCommand(m_config, line).status == MatchResult::Ok) {
        setMode(Mode::Config);
        return run(Mode::Config, line, promptOffset);
    }
    if (!quiet) {
        out(QString(promptOffset + match.errorColumn, ' ') + "^\n"
            + "% Invalid input detected at '^' marker.\n\n");
    }
    return false;
}

QString IosSession::complete(const QString &line)
{
    return completeLine(tree(m_mode), line);
}

void IosSession::interrupt()
{
    if (!m_busy)
        return;
    if (m_ping && !m_ping->finished()) {
        m_ping->cancel(); // prints the success rate
    } else if (m_trace && !m_trace->finished()) {
        m_trace->onFinished = nullptr;
        m_trace->cancel();
        out("\n");
        setBusy(false);
    }
}

// ---- EXEC commands ----

void IosSession::ping(const QString &target)
{
    if (!m_router) {
        out("% No IP address configured on this device\n");
        return;
    }
    const Ipv4Address address = *Ipv4Address::parse(target);
    out(QString("\nType escape sequence to abort.\n"
                "Sending 5, 100-byte ICMP Echos to %1, timeout is 2 seconds:\n")
            .arg(address.toString()));
    m_ping = std::make_unique<PingProcess>(ipHostOf(m_device), address, 5);
    m_ping->onProbe = [this](const ProbeResult &r) {
        switch (r.status) {
        case ProbeResult::Reply: out("!"); break;
        case ProbeResult::Timeout: out("."); break;
        case ProbeResult::SendFailed: out("."); break;
        case ProbeResult::Unreachable: out("U"); break;
        case ProbeResult::TtlExpired: out("&"); break;
        }
    };
    m_ping->onFinished = [this](int sent, int received, Time min, Time max, Time avg) {
        QString line = QString("\nSuccess rate is %1 percent (%2/%3)")
                           .arg(sent ? received * 100 / sent : 0).arg(received).arg(sent);
        if (received > 0)
            line += QString(", round-trip min/avg/max = %1/%2/%3 ms").arg(msec(min), msec(avg), msec(max));
        out(line + "\n\n");
        setBusy(false);
    };
    setBusy(true);
    m_ping->start();
}

void IosSession::traceroute(const QString &target)
{
    if (!m_router) {
        out("% No IP address configured on this device\n");
        return;
    }
    const Ipv4Address address = *Ipv4Address::parse(target);
    out(QString("Type escape sequence to abort.\nTracing the route to %1\n\n").arg(address.toString()));
    m_trace = std::make_unique<TracerouteProcess>(ipHostOf(m_device), address);
    m_trace->onHop = [this](const TracerouteProcess::Hop &hop) {
        QString line = QString("%1   ").arg(hop.ttl, 3);
        bool addressShown = false;
        for (const ProbeResult &probe : hop.probes) {
            if (probe.status == ProbeResult::Timeout || probe.status == ProbeResult::SendFailed) {
                line += "*  ";
                continue;
            }
            if (!addressShown) {
                line += probe.from.toString() + "   ";
                addressShown = true;
            }
            line += probe.status == ProbeResult::Unreachable ? QString("!N  ") : msec(probe.rtt) + " msec  ";
        }
        while (line.endsWith(' '))
            line.chop(1);
        out(line + "\n");
    };
    m_trace->onFinished = [this](bool) {
        out("\n");
        setBusy(false);
    };
    setBusy(true);
    m_trace->start();
}

void IosSession::showIpInterfaceBrief()
{
    QString text = "Interface              IP-Address      OK? Method Status                Protocol\n";
    for (const auto &iface : m_device.interfaces()) {
        const QString status = !iface->adminUp ? "administratively down" : iface->isUp() ? "up" : "down";
        text += QString("%1 %2 YES %3 %4 %5\n")
                    .arg(iface->name, -22)
                    .arg(iface->hasAddress ? iface->address.toString() : QString("unassigned"), -15)
                    .arg(iface->hasAddress ? "manual" : "unset", -6)
                    .arg(status, -21)
                    .arg(iface->isUp() ? "up" : "down");
    }
    out(text);
}

void IosSession::showIpRoute()
{
    const std::vector<Route> table = m_router->routingTable();
    QString text = "Codes: C - connected, S - static, * - candidate default\n\n";
    QString lastResort = "Gateway of last resort is not set";
    for (const Route &route : table) {
        if (!route.connected && route.network.prefix() == 0)
            lastResort = QString("Gateway of last resort is %1 to network 0.0.0.0").arg(route.nextHop.toString());
    }
    text += lastResort + "\n\n";
    for (const Route &route : table) {
        if (route.connected) {
            text += QString("C    %1 is directly connected, %2\n").arg(route.network.toString(), route.iface->name);
        } else {
            text += QString("%1 %2 [1/0] via %3\n")
                        .arg(route.network.prefix() == 0 ? "S*  " : "S   ", route.network.toString(),
                             route.nextHop.toString());
        }
    }
    out(text);
}

void IosSession::showRunningConfig()
{
    QString text = "Building configuration...\n\nCurrent configuration:\n!\n";
    text += QString("hostname %1\n!\n").arg(m_device.hostname);
    if (m_mls && m_mls->ipRouting)
        text += "ip routing\n!\n";
    for (const auto &iface : m_device.interfaces()) {
        text += QString("interface %1\n").arg(iface->name);
        if (!iface->description.isEmpty())
            text += QString(" description %1\n").arg(iface->description);
        if (m_mls && !iface->switchport)
            text += " no switchport\n";
        if (m_router && !iface->switchport) {
            if (iface->hasAddress)
                text += QString(" ip address %1 %2\n").arg(iface->address.toString(), iface->network().mask().toString());
            else
                text += " no ip address\n";
        }
        if (iface->clockRate != 0)
            text += QString(" clock rate %1\n").arg(iface->clockRate);
        if (!iface->adminUp)
            text += " shutdown\n";
        text += "!\n";
    }
    if (m_router) {
        for (const Route &route : m_router->staticRoutes()) {
            text += QString("ip route %1 %2 %3\n")
                        .arg(route.network.address().toString(), route.network.mask().toString(),
                             route.nextHop.toString());
        }
        if (!m_router->staticRoutes().empty())
            text += "!\n";
    }
    out(text + "end\n");
}

void IosSession::showArp()
{
    QString text = "Protocol  Address          Age (min)  Hardware Addr   Type   Interface\n";
    const auto row = [](Ipv4Address ip, const QString &age, MacAddress mac, const Interface *iface) {
        return QString("Internet  %1 %2  %3  ARPA   %4\n")
            .arg(ip.toString(), -16).arg(age, 9).arg(mac.toCiscoString(), iface->name);
    };
    for (const auto &iface : m_device.interfaces()) {
        if (iface->hasAddress)
            text += row(iface->address, "-", iface->mac, iface.get());
    }
    for (const auto &entry : m_router->ip().arpTable())
        text += row(entry.ip, "0", entry.mac, entry.iface);
    out(text);
}

void IosSession::showMacTable()
{
    QString text = "          Mac Address Table\n"
                   "-------------------------------------------\n\n"
                   "Vlan    Mac Address       Type        Ports\n"
                   "----    -----------       --------    -----\n\n";
    for (const auto &entry : macEntries())
        text += QString("   1    %1    DYNAMIC     %2\n").arg(entry.mac.toCiscoString(), entry.port->shortName());
    out(text);
}

std::vector<Bridge::Entry> IosSession::macEntries() const
{
    return m_switch ? m_switch->macTable() : m_mls ? m_mls->bridge().table() : std::vector<Bridge::Entry>();
}

void IosSession::showInterfaces()
{
    QString text;
    for (const auto &iface : m_device.interfaces()) {
        const QString status = !iface->adminUp ? "administratively down" : iface->isUp() ? "up" : "down";
        text += QString("%1 is %2, line protocol is %3\n").arg(iface->name, status, iface->isUp() ? "up" : "down");
        text += QString("  Hardware address is %1\n").arg(iface->mac.toCiscoString());
        if (!iface->description.isEmpty())
            text += QString("  Description: %1\n").arg(iface->description);
        if (iface->hasAddress)
            text += QString("  Internet address is %1/%2\n").arg(iface->address.toString()).arg(iface->prefix);
    }
    out(text);
}

// ---- configuration commands ----

void IosSession::enterInterface(const QString &name)
{
    Interface *iface = m_device.interface(name);
    if (!iface) {
        out("%Invalid interface type and number\n");
        return;
    }
    m_interface = iface;
    m_mode = Mode::ConfigIf;
    stateChanged();
}

void IosSession::setShutdown(bool shutdown)
{
    Interface &iface = *m_interface;
    if (iface.adminUp == !shutdown)
        return;
    const bool wasUp = iface.isUp();
    m_device.setAdminUp(iface, !shutdown);
    QString text;
    if (shutdown) {
        text += QString("%LINK-5-CHANGED: Interface %1, changed state to administratively down\n").arg(iface.name);
    } else {
        text += QString("%LINK-5-CHANGED: Interface %1, changed state to %2\n").arg(iface.name, iface.isUp() ? "up" : "down");
    }
    if (wasUp != iface.isUp()) {
        text += QString("%LINEPROTO-5-UPDOWN: Line protocol on Interface %1, changed state to %2\n")
                    .arg(iface.name, iface.isUp() ? "up" : "down");
    }
    out(text);
}

void IosSession::ipAddress(const QString &addressText, const QString &maskText)
{
    const Ipv4Address address = *Ipv4Address::parse(addressText);
    const Ipv4Address mask = *Ipv4Address::parse(maskText);
    const auto prefix = Ipv4Network::prefixFromMask(mask);
    if (!prefix || *prefix == 0) {
        out(QString("Bad mask 0x%1 for address %2\n")
                .arg(QString::number(mask.value(), 16).toUpper().rightJustified(8, '0'), address.toString()));
        return;
    }
    const Result valid = validateHostAddress(address, *prefix);
    if (!valid) {
        if (valid.error.startsWith("Address is"))
            out(QString("Bad mask /%1 for address %2\n").arg(*prefix).arg(address.toString()));
        else
            out(QString("Not a valid host address - %1\n").arg(address.toString()));
        return;
    }
    const Result set = m_router->setInterfaceAddress(*m_interface, address, *prefix);
    if (!set)
        out(QString("% %1\n").arg(set.error));
}

void IosSession::ipRoute(const QStringList &args, bool remove)
{
    const Ipv4Address network = *Ipv4Address::parse(args[0]);
    const Ipv4Address mask = *Ipv4Address::parse(args[1]);
    const Ipv4Address nextHop = *Ipv4Address::parse(args[2]);
    const auto prefix = Ipv4Network::prefixFromMask(mask);
    if (!prefix || Ipv4Network(network, *prefix).address() != network) {
        out("%Inconsistent address and mask\n");
        return;
    }
    const Ipv4Network destination(network, *prefix);
    if (remove) {
        if (!m_router->removeStaticRoute(destination, nextHop))
            out("%No matching route to delete\n");
        return;
    }
    if (nextHop.isNull() || m_router->ip().isLocalAddress(nextHop)) {
        out("%Invalid next hop address (it's this router)\n");
        return;
    }
    m_router->addStaticRoute(destination, nextHop);
}

} // namespace sim
