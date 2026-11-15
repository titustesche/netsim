#include "cli/iossession.h"

#include "core/topology.h"

#include <QRegularExpression>
#include <algorithm>

namespace sim {

static QString msec(Time rtt)
{
    return QString::number((rtt + kMs / 2) / kMs);
}

IosSession::IosSession(Device &device) : m_device(device)
{
    m_router = dynamic_cast<Router *>(&device);
    m_sw = dynamic_cast<MultilayerSwitch *>(&device);
    m_isRouter = device.kind() == DeviceKind::Router;
    m_layer3 = m_isRouter || (m_sw && m_sw->isLayer3());
    buildTrees();
}

IosSession::~IosSession() = default;

QString IosSession::prompt() const
{
    switch (m_mode) {
    case Mode::UserExec: return m_device.hostname + ">";
    case Mode::PrivExec: return m_device.hostname + "#";
    case Mode::Config: return m_device.hostname + "(config)#";
    case Mode::ConfigIf: return m_device.hostname + (m_interface && m_interface->parent ? "(config-subif)#" : "(config-if)#");
    case Mode::ConfigVlan: return m_device.hostname + "(config-vlan)#";
    case Mode::ConfigDhcp: return m_device.hostname + "(dhcp-config)#";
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
    case Mode::ConfigVlan: return m_configVlan;
    case Mode::ConfigDhcp: return m_configDhcp;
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
    specs.push_back({"show arp", "ARP table", [this](const QStringList &) { showArp(); }});
    if (m_layer3)
        specs.push_back({"show ip route", "IP routing table", [this](const QStringList &) { showIpRoute(); }});
    specs.push_back({"show ip dhcp binding", "DHCP address bindings", [this](const QStringList &) { showDhcpBinding(); }});
    specs.push_back({"show ip dhcp pool", "DHCP pools information", [this](const QStringList &) { showDhcpPool(); }});
    if (m_sw) {
        specs.push_back({"show mac address-table", "MAC forwarding table",
                         [this](const QStringList &) { showMacTable(); }});
        specs.push_back({"show vlan brief", "VTP all VLAN status in brief", [this](const QStringList &) { showVlanBrief(); }});
        specs.push_back({"show vlan", "VLAN status", [this](const QStringList &) { showVlanBrief(); }});
        specs.push_back({"show interfaces trunk", "Show interface trunk information",
                         [this](const QStringList &) { showInterfacesTrunk(); }});
    }
    if (!privileged)
        return;
    specs.push_back({"show running-config", "Current operating configuration",
                     [this](const QStringList &) { showRunningConfig(); }});
    specs.push_back({"clear arp-cache", "Delete all ARP table entries",
                     [this](const QStringList &) { m_router->ip().clearArp(); }});
    specs.push_back({"clear ip dhcp binding *", "Forget all DHCP address bindings",
                     [this](const QStringList &) { m_router->dhcpServer().clearBindings(); }});
    if (m_sw) {
        specs.push_back({"clear mac address-table", "Delete all MAC table entries",
                         [this](const QStringList &) { m_sw->bridge().clear(); }});
    }
}

std::optional<int> IosSession::vlanNumber(const QString &text)
{
    bool ok = false;
    const int vlan = text.toInt(&ok);
    if (!ok || !MultilayerSwitch::validVlanId(vlan)) {
        out("% Invalid VLAN number: use 1 to 4094\n");
        return std::nullopt;
    }
    return vlan;
}

bool IosSession::requireSwitchport()
{
    if (m_interface->switchport)
        return true;
    out(m_interface->isVirtual() ? "% This command applies only to physical switch ports\n"
                                 : "% This is a routed port; use \"switchport\" first\n");
    return false;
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

    // ---- every configuration mode shares these ----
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
    m_config.push_back({"no interface <interface>", "Remove a subinterface or VLAN interface",
                        [this](const QStringList &a) { removeInterfaceCommand(a[0]); }});
    if (m_layer3) {
        m_config.push_back({"ip route <ip> <mask> <ip>", "Establish a static route",
                            [this](const QStringList &a) { ipRoute(a, false); }});
        m_config.push_back({"no ip route <ip> <mask> <ip>", "Remove a static route",
                            [this](const QStringList &a) { ipRoute(a, true); }});
    }
    // ---- DHCP server ----
    m_config.push_back({"ip dhcp pool <word>", "Configure a DHCP address pool", [this](const QStringList &a) {
                            m_poolName = m_router->dhcpServer().addPool(a[0]).name;
                            m_mode = Mode::ConfigDhcp;
                            m_interface = nullptr;
                            stateChanged();
                        }});
    m_config.push_back({"no ip dhcp pool <word>", "Remove a DHCP address pool", [this](const QStringList &a) {
                            if (!m_router->dhcpServer().removePool(a[0]))
                                out(QString("% %1 is not in the database.\n").arg(a[0]));
                        }});
    m_config.push_back({"ip dhcp excluded-address <ip>", "Prevent DHCP from assigning an address",
                        [this](const QStringList &a) { dhcpExcluded(a[0], a[0], false); }});
    m_config.push_back({"ip dhcp excluded-address <ip> <ip>", "Prevent DHCP from assigning a range of addresses",
                        [this](const QStringList &a) { dhcpExcluded(a[0], a[1], false); }});
    m_config.push_back({"no ip dhcp excluded-address <ip>", "Let DHCP assign the address again",
                        [this](const QStringList &a) { dhcpExcluded(a[0], a[0], true); }});
    m_config.push_back({"no ip dhcp excluded-address <ip> <ip>", "Let DHCP assign the range again",
                        [this](const QStringList &a) { dhcpExcluded(a[0], a[1], true); }});
    if (m_sw) {
        m_config.push_back({"vlan <word>", "VLAN commands", [this](const QStringList &a) { enterVlan(a[0]); }});
        m_config.push_back({"no vlan <word>", "Delete a VLAN", [this](const QStringList &a) {
                                if (const auto vlan = vlanNumber(a[0])) {
                                    const Result removed = m_sw->removeVlan(*vlan);
                                    if (!removed)
                                        out(QString("% %1\n").arg(removed.error));
                                }
                            }});
        if (m_sw->isLayer3()) {
            m_config.push_back({"ip routing", "Enable IP routing", [this](const QStringList &) { m_sw->setIpRouting(true); }});
            m_config.push_back({"no ip routing", "Disable IP routing", [this](const QStringList &) { m_sw->setIpRouting(false); }});
        } else {
            // A layer 2 switch reaches other networks through one gateway: a default route for its own traffic.
            m_config.push_back({"ip default-gateway <ip>", "Specify default gateway (if not routing IP)",
                                [this](const QStringList &a) {
                                    for (const Route &old : std::vector<Route>(m_router->staticRoutes()))
                                        m_router->removeStaticRoute(old.network, old.nextHop);
                                    m_router->addStaticRoute(Ipv4Network(Ipv4Address(), 0), *Ipv4Address::parse(a[0]));
                                }});
            m_config.push_back({"no ip default-gateway", "Remove the default gateway", [this](const QStringList &) {
                                    for (const Route &old : std::vector<Route>(m_router->staticRoutes()))
                                        m_router->removeStaticRoute(old.network, old.nextHop);
                                }});
        }
    }
    m_config.push_back({"exit", "Exit from configure mode", [this](const QStringList &) { setMode(Mode::PrivExec); }});
    addCommon(m_config);

    // ---- VLAN configuration ----
    m_configVlan.push_back({"name <word>", "Ascii name of the VLAN", [this](const QStringList &a) {
                                m_sw->createVlan(m_vlanId, a[0]);
                            }});
    m_configVlan.push_back({"vlan <word>", "VLAN commands", [this](const QStringList &a) { enterVlan(a[0]); }});
    m_configVlan.push_back({"exit", "Apply changes and exit", [this](const QStringList &) { setMode(Mode::Config); }});
    addCommon(m_configVlan);

    // ---- DHCP pool configuration ----
    m_configDhcp.push_back({"network <ip> <mask>", "Network number and mask of the pool", [this](const QStringList &a) {
                                const Ipv4Address network = *Ipv4Address::parse(a[0]);
                                const auto prefix = Ipv4Network::prefixFromMask(*Ipv4Address::parse(a[1]));
                                if (!prefix)
                                    out("% Bad mask\n");
                                else
                                    report(m_router->dhcpServer().setPoolNetwork(m_poolName, Ipv4Network(network, *prefix)));
                            }});
    m_configDhcp.push_back({"default-router <ip>", "Default gateway handed to clients", [this](const QStringList &a) {
                                report(m_router->dhcpServer().setPoolRouter(m_poolName, Ipv4Address::parse(a[0])));
                            }});
    m_configDhcp.push_back({"no default-router", "Hand out no default gateway", [this](const QStringList &) {
                                report(m_router->dhcpServer().setPoolRouter(m_poolName, std::nullopt));
                            }});
    m_configDhcp.push_back({"dns-server <ip>", "DNS server handed to clients", [this](const QStringList &a) {
                                report(m_router->dhcpServer().setPoolDns(m_poolName, Ipv4Address::parse(a[0])));
                            }});
    m_configDhcp.push_back({"no dns-server", "Hand out no DNS server", [this](const QStringList &) {
                                report(m_router->dhcpServer().setPoolDns(m_poolName, std::nullopt));
                            }});
    m_configDhcp.push_back({"exit", "Exit from DHCP pool configuration mode", [this](const QStringList &) { setMode(Mode::Config); }});
    addCommon(m_configDhcp);

    // ---- interface configuration ----
    m_configIf.push_back({"ip address <ip> <mask>", "Set the IP address of the interface",
                          [this](const QStringList &a) { ipAddress(a[0], a[1]); }});
    m_configIf.push_back({"no ip address", "Remove the IP address", [this](const QStringList &) {
                              if (!m_interface->switchport)
                                  m_router->clearInterfaceAddress(*m_interface);
                          }});
    if (m_sw) {
        if (m_sw->isLayer3()) {
            m_configIf.push_back({"switchport", "Make this a layer 2 port", [this](const QStringList &) {
                                      const Result r = m_sw->setSwitchport(*m_interface, true);
                                      if (!r)
                                          out(QString("% %1\n").arg(r.error));
                                  }});
            m_configIf.push_back({"no switchport", "Make this a routed (layer 3) port", [this](const QStringList &) {
                                      const Result r = m_sw->setSwitchport(*m_interface, false);
                                      if (!r)
                                          out(QString("% %1\n").arg(r.error));
                                  }});
            m_configIf.push_back({"switchport trunk encapsulation dot1q", "Use 802.1Q tagging on the trunk",
                                  [this](const QStringList &) { // the only encapsulation there is
                                      if (requireSwitchport())
                                          m_interface->trunkEncapsulation = true;
                                  }});
        }
        m_configIf.push_back({"switchport mode access", "Carry a single VLAN, untagged", [this](const QStringList &) {
                                  if (requireSwitchport()) {
                                      m_sw->setTrunk(*m_interface, false);
                                      m_interface->modeExplicit = true;
                                  }
                              }});
        m_configIf.push_back({"switchport mode trunk", "Carry several VLANs, 802.1Q tagged", [this](const QStringList &) {
                                  if (requireSwitchport()) {
                                      m_sw->setTrunk(*m_interface, true);
                                      m_interface->modeExplicit = true;
                                  }
                              }});
        m_configIf.push_back({"switchport access vlan <word>", "Set the VLAN of an access port", [this](const QStringList &a) {
                                  const auto vlan = vlanNumber(a[0]);
                                  if (!vlan || !requireSwitchport())
                                      return;
                                  if (!m_sw->vlans().contains(*vlan))
                                      out(QString("% Access VLAN does not exist. Creating vlan %1\n").arg(*vlan));
                                  m_sw->setAccessVlan(*m_interface, *vlan);
                              }});
        m_configIf.push_back({"no switchport access vlan", "Back to VLAN 1", [this](const QStringList &) {
                                  if (requireSwitchport())
                                      m_sw->setAccessVlan(*m_interface, 1);
                              }});
        m_configIf.push_back({"switchport trunk native vlan <word>", "Untagged VLAN of the trunk", [this](const QStringList &a) {
                                  const auto vlan = vlanNumber(a[0]);
                                  if (vlan && requireSwitchport())
                                      m_sw->setNativeVlan(*m_interface, *vlan);
                              }});
        m_configIf.push_back({"switchport trunk allowed vlan <word>", "VLANs carried by the trunk (e.g. 10,20,30-35 or all)",
                              [this](const QStringList &a) {
                                  if (!requireSwitchport())
                                      return;
                                  QSet<int> allowed;
                                  if (a[0].compare("all", Qt::CaseInsensitive) != 0) {
                                      for (const QString &part : a[0].split(',', Qt::SkipEmptyParts)) {
                                          bool okFirst = false, okLast = false;
                                          const int first = part.section('-', 0, 0).toInt(&okFirst);
                                          const int last = part.contains('-') ? part.section('-', 1, 1).toInt(&okLast) : first;
                                          okLast = okLast || !part.contains('-');
                                          if (!okFirst || !okLast || !MultilayerSwitch::validVlanId(first)
                                              || !MultilayerSwitch::validVlanId(last) || last < first) {
                                              out("% Bad VLAN list\n");
                                              return;
                                          }
                                          for (int v = first; v <= last; ++v)
                                              allowed.insert(v);
                                      }
                                  }
                                  m_sw->setAllowedVlans(*m_interface, allowed);
                              }});
    }
    if (!m_sw || m_sw->isLayer3()) {
        m_configIf.push_back({"encapsulation dot1q <word>", "VLAN of this subinterface", [this](const QStringList &a) {
                                  const auto vlan = vlanNumber(a[0]);
                                  if (!vlan)
                                      return;
                                  const Result r = m_router->setEncapsulation(*m_interface, *vlan, false);
                                  if (!r)
                                      out(QString("% %1\n").arg(r.error));
                              }});
        m_configIf.push_back({"encapsulation dot1q <word> native", "VLAN of this subinterface, sent untagged",
                              [this](const QStringList &a) {
                                  const auto vlan = vlanNumber(a[0]);
                                  if (!vlan)
                                      return;
                                  const Result r = m_router->setEncapsulation(*m_interface, *vlan, true);
                                  if (!r)
                                      out(QString("% %1\n").arg(r.error));
                              }});
    }
    if (m_layer3) {
        m_configIf.push_back({"ip helper-address <ip>", "Pass DHCP broadcasts on to this server", [this](const QStringList &a) {
                                  if (m_interface->switchport)
                                      out("% This command applies only to routed interfaces\n");
                                  else
                                      m_router->setHelperAddress(*m_interface, Ipv4Address::parse(a[0]));
                              }});
        m_configIf.push_back({"no ip helper-address", "Stop passing DHCP broadcasts on", [this](const QStringList &) {
                                  m_router->setHelperAddress(*m_interface, std::nullopt);
                              }});
    }
    if (m_isRouter) {
        m_configIf.push_back({"clock rate <word>", "Serial clock rate in bits per second", [this](const QStringList &a) {
                                  bool ok = false;
                                  const uint rate = a[0].toUInt(&ok);
                                  if (m_interface->media != PortMedia::Serial || m_interface->isVirtual()) {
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

void IosSession::enterVlan(const QString &id)
{
    const auto vlan = vlanNumber(id);
    if (!vlan)
        return;
    m_sw->createVlan(*vlan);
    m_vlanId = *vlan;
    m_mode = Mode::ConfigVlan;
    m_interface = nullptr;
    stateChanged();
}

void IosSession::removeInterfaceCommand(const QString &name)
{
    Interface *iface = m_device.interface(name);
    if (!iface) {
        out("%Invalid interface type and number\n");
    } else if (iface->parent) {
        m_router->removeSubinterface(*iface);
    } else if (iface->svi > 0 && m_sw) {
        m_sw->removeVlanInterface(iface->svi);
    } else {
        out("% Removal of physical interfaces is not permitted\n");
    }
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
    if ((mode == Mode::ConfigIf || mode == Mode::ConfigVlan || mode == Mode::ConfigDhcp) && matchCommand(m_config, line).status == MatchResult::Ok) {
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
        if (iface->media == PortMedia::Other)
            continue; // not simulated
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

// "10,20,30-32" from a set of VLAN numbers.
static QString vlanList(const QSet<int> &vlans)
{
    QList<int> sorted(vlans.begin(), vlans.end());
    std::sort(sorted.begin(), sorted.end());
    QStringList parts;
    for (int i = 0; i < sorted.size();) {
        int j = i;
        while (j + 1 < sorted.size() && sorted[j + 1] == sorted[j] + 1)
            ++j;
        parts << (j == i ? QString::number(sorted[i]) : QString("%1-%2").arg(sorted[i]).arg(sorted[j]));
        i = j + 1;
    }
    return parts.join(',');
}

void IosSession::showRunningConfig()
{
    QString text = "Building configuration...\n\nCurrent configuration:\n!\n";
    text += QString("hostname %1\n!\n").arg(m_device.hostname);
    if (m_sw && m_sw->ipRouting)
        text += "ip routing\n!\n";
    const DhcpServer &dhcp = m_router->dhcpServer();
    for (const DhcpServer::Range &range : dhcp.excluded()) {
        text += QString("ip dhcp excluded-address %1%2\n")
                    .arg(range.low.toString(), range.high == range.low ? QString() : " " + range.high.toString());
    }
    if (!dhcp.excluded().empty())
        text += "!\n";
    for (const DhcpPool &pool : dhcp.pools()) {
        text += QString("ip dhcp pool %1\n").arg(pool.name);
        if (pool.hasNetwork)
            text += QString(" network %1 %2\n").arg(pool.network.address().toString(), pool.network.mask().toString());
        if (!pool.defaultRouter.isNull())
            text += QString(" default-router %1\n").arg(pool.defaultRouter.toString());
        if (!pool.dnsServer.isNull())
            text += QString(" dns-server %1\n").arg(pool.dnsServer.toString());
        text += "!\n";
    }
    if (m_sw) {
        for (auto it = m_sw->vlans().begin(); it != m_sw->vlans().end(); ++it) {
            if (it.key() != 1)
                text += QString("vlan %1\n name %2\n!\n").arg(it.key()).arg(it.value());
        }
    }
    for (const auto &iface : m_device.interfaces()) {
        // A port NetSim does not simulate (a console port) is not an IOS interface; one of a
        // module NetSim cannot simulate shows only the lines it was given.
        const bool other = iface->media == PortMedia::Other;
        if (other && iface->extraConfig.isEmpty())
            continue;
        text += QString("interface %1\n").arg(iface->name);
        if (other) {
            text += iface->extraConfig.join('\n') + "\n!\n";
            continue;
        }
        if (!iface->description.isEmpty())
            text += QString(" description %1\n").arg(iface->description);
        if (iface->parent && iface->dot1q > 0)
            text += QString(" encapsulation dot1Q %1%2\n").arg(iface->dot1q).arg(iface->dot1qNative ? " native" : "");
        if (iface->switchport) {
            if (iface->accessVlan != 1)
                text += QString(" switchport access vlan %1\n").arg(iface->accessVlan);
            if (iface->nativeVlan != 1)
                text += QString(" switchport trunk native vlan %1\n").arg(iface->nativeVlan);
            if (!iface->allowedVlans.isEmpty())
                text += QString(" switchport trunk allowed vlan %1\n").arg(vlanList(iface->allowedVlans));
            if (iface->trunkEncapsulation)
                text += " switchport trunk encapsulation dot1q\n";
            if (iface->mode == SwitchportMode::Trunk)
                text += " switchport mode trunk\n";
            else if (iface->modeExplicit)
                text += " switchport mode access\n";
        } else {
            if (m_sw && !iface->isVirtual())
                text += " no switchport\n";
            if (iface->hasAddress)
                text += QString(" ip address %1 %2\n").arg(iface->address.toString(), iface->network().mask().toString());
            else
                text += " no ip address\n";
            if (iface->hasHelper)
                text += QString(" ip helper-address %1\n").arg(iface->helperAddress.toString());
        }
        if (iface->clockRate != 0)
            text += QString(" clock rate %1\n").arg(iface->clockRate);
        if (!iface->adminUp)
            text += " shutdown\n";
        for (const QString &line : iface->extraConfig) // kept, not simulated: at the end of the block
            text += line + "\n";
        text += "!\n";
    }
    if (m_layer3) {
        for (const Route &route : m_router->staticRoutes()) {
            text += QString("ip route %1 %2 %3\n")
                        .arg(route.network.address().toString(), route.network.mask().toString(),
                             route.nextHop.toString());
        }
    } else {
        for (const Route &route : m_router->staticRoutes())
            text += QString("ip default-gateway %1\n").arg(route.nextHop.toString());
    }
    if (!m_router->staticRoutes().empty())
        text += "!\n";
    // Global lines NetSim keeps but does not simulate (NAT, OSPF, ACLs, ...), after its own.
    for (const QString &line : m_device.extraConfig)
        text += line + "\n";
    if (!m_device.extraConfig.isEmpty() && m_device.extraConfig.last() != "!")
        text += "!\n";
    out(text + "end\n");
}

void IosSession::report(const Result &result)
{
    if (!result)
        out(QString("% %1\n").arg(result.error));
}

void IosSession::dhcpExcluded(const QString &low, const QString &high, bool remove)
{
    const Ipv4Address first = *Ipv4Address::parse(low), last = *Ipv4Address::parse(high);
    if (!remove)
        report(m_router->dhcpServer().addExcluded(first, last));
    else if (!m_router->dhcpServer().removeExcluded(first, last))
        out("% Range is not in the database.\n");
}

void IosSession::showDhcpBinding()
{
    QString text = "IP address       Client-ID/              Lease expiration        Type\n"
                   "                 Hardware address\n";
    std::vector<DhcpBinding> bindings = m_router->dhcpServer().bindings();
    std::sort(bindings.begin(), bindings.end(), [](const DhcpBinding &a, const DhcpBinding &b) { return a.address < b.address; });
    for (const DhcpBinding &b : bindings)
        text += QString("%1 %2 --                      Automatic\n").arg(b.address.toString(), -16).arg(b.mac.toCiscoString(), -23);
    out(text);
}

void IosSession::showDhcpPool()
{
    const DhcpServer &dhcp = m_router->dhcpServer();
    QString text;
    for (const DhcpPool &pool : dhcp.pools()) {
        const auto leased = std::count_if(dhcp.bindings().begin(), dhcp.bindings().end(),
                                          [&](const DhcpBinding &b) { return b.pool == pool.name; });
        text += QString("\nPool %1 :\n").arg(pool.name);
        if (!pool.hasNetwork) {
            text += " No network configured\n";
            continue;
        }
        const quint32 total = pool.network.lastHost().value() - pool.network.firstHost().value() + 1;
        text += QString(" Total addresses                : %1\n"
                        " Leased addresses               : %2\n"
                        " Default router                 : %3\n"
                        " DNS server                     : %4\n"
                        " IP address range               : %5 - %6\n")
                    .arg(total).arg(leased)
                    .arg(pool.defaultRouter.isNull() ? QString("none") : pool.defaultRouter.toString(),
                         pool.dnsServer.isNull() ? QString("none") : pool.dnsServer.toString(),
                         pool.network.firstHost().toString(), pool.network.lastHost().toString());
    }
    out(text.isEmpty() ? QString("\n") : text);
}

void IosSession::showVlanBrief()
{
    QString text = "\nVLAN Name                             Status    Ports\n"
                   "---- -------------------------------- --------- -------------------------------\n";
    for (auto it = m_sw->vlans().begin(); it != m_sw->vlans().end(); ++it) {
        QStringList ports;
        for (const auto &iface : m_device.interfaces()) {
            if (iface->switchport && iface->mode == SwitchportMode::Access && iface->accessVlan == it.key())
                ports << iface->shortName();
        }
        // Four ports per line, continuation lines indented under the Ports column.
        QStringList lines;
        for (int i = 0; i < ports.size(); i += 4)
            lines << ports.mid(i, 4).join(", ") + (i + 4 < ports.size() ? "," : "");
        text += QString("%1 %2 active    %3\n").arg(it.key(), -4).arg(it.value(), -32).arg(lines.value(0));
        for (int i = 1; i < lines.size(); ++i)
            text += QString(48, ' ') + lines[i] + "\n";
    }
    out(text);
}

void IosSession::showInterfacesTrunk()
{
    QString head = "Port        Mode         Encapsulation  Status        Native vlan\n";
    QString allowed = "\nPort        Vlans allowed on trunk\n";
    bool any = false;
    for (const auto &iface : m_device.interfaces()) {
        if (!iface->switchport || iface->mode != SwitchportMode::Trunk || !iface->isUp())
            continue;
        any = true;
        head += QString("%1 on           802.1q         trunking      %2\n").arg(iface->shortName(), -11).arg(iface->nativeVlan);
        allowed += QString("%1 %2\n").arg(iface->shortName(), -11)
                       .arg(iface->allowedVlans.isEmpty() ? QString("1-4094") : vlanList(iface->allowedVlans));
    }
    out(any ? head + allowed : QString("\n"));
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
        text += QString("%1    %2    DYNAMIC     %3\n").arg(entry.vlan, 4).arg(entry.mac.toCiscoString(), entry.port->shortName());
    out(text);
}

std::vector<Bridge::Entry> IosSession::macEntries() const
{
    return m_sw ? m_sw->bridge().table() : std::vector<Bridge::Entry>();
}

void IosSession::showInterfaces()
{
    QString text;
    for (const auto &iface : m_device.interfaces()) {
        if (iface->media == PortMedia::Other)
            continue; // not simulated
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
    if (!iface && name.startsWith("Vlan") && m_sw) {
        // "interface vlan 10" creates the VLAN interface.
        const Result created = m_sw->createVlanInterface(name.mid(4).toInt(), &iface);
        if (!created)
            out(QString("% %1\n").arg(created.error));
    } else if (!iface && name.contains('.')) {
        // "interface g0/0.10" creates the subinterface.
        Interface *parent = m_device.interface(name.section('.', 0, 0));
        if (parent) {
            const Result created = m_router->addSubinterface(*parent, name.section('.', 1, 1).toInt(), &iface);
            if (!created)
                out(QString("% %1\n").arg(created.error));
        }
    }
    if (!iface) {
        out("%Invalid interface type and number\n");
        return;
    }
    if (iface->media == PortMedia::Other) {
        out(QString("% %1 is not simulated yet\n").arg(iface->name));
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
