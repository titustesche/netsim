#include "core/runningconfig.h"

#include "core/multilayerswitch.h"

#include <QList>
#include <algorithm>

namespace sim {

QString vlanList(const QSet<int> &vlans)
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

namespace {

// Builds the owned blocks and the printed text side by side, so that both always agree (except
// for owned lines IOS never prints, such as " no shutdown").
struct Builder {
    std::vector<ConfigBlock> blocks{ConfigBlock{}};
    QString text;

    void global(const QString &line)
    {
        blocks.front().lines << line;
        text += line + "\n";
    }
    void open(const QString &header)
    {
        blocks.push_back({header, {}});
        text += header + "\n";
    }
    void line(const QString &line)
    {
        blocks.back().lines << line;
        text += line + "\n";
    }
    void kept(const QString &line) { text += line + "\n"; } // printed, not owned
    void silent(const QString &line) { blocks.back().lines << line; } // owned, not printed (IOS never shows it)
};

void build(const Device &device, Builder &out)
{
    const auto *router = dynamic_cast<const Router *>(&device);
    const auto *sw = dynamic_cast<const MultilayerSwitch *>(&device);
    const bool layer3 = device.kind() == DeviceKind::Router || (sw && sw->isLayer3());

    out.global(QString("hostname %1").arg(device.hostname));
    out.kept("!");
    if (sw && sw->ipRouting) {
        out.global("ip routing");
        out.kept("!");
    } else if (sw && sw->isLayer3() && sw->noIpRoutingLine) {
        out.global("no ip routing");
        out.kept("!");
    }
    if (router) {
        const DhcpServer &dhcp = router->dhcpServer();
        for (const DhcpServer::Range &range : dhcp.excluded()) {
            out.global(QString("ip dhcp excluded-address %1%2")
                           .arg(range.low.toString(), range.high == range.low ? QString() : " " + range.high.toString()));
        }
        if (!dhcp.excluded().empty())
            out.kept("!");
        for (const DhcpPool &pool : dhcp.pools()) {
            out.open(QString("ip dhcp pool %1").arg(pool.name));
            if (pool.hasNetwork)
                out.line(QString(" network %1 %2").arg(pool.network.address().toString(), pool.network.mask().toString()));
            if (!pool.defaultRouter.isNull())
                out.line(QString(" default-router %1").arg(pool.defaultRouter.toString()));
            if (!pool.dnsServer.isNull())
                out.line(QString(" dns-server %1").arg(pool.dnsServer.toString()));
            out.kept("!");
        }
    }
    if (sw) {
        for (auto it = sw->vlans().begin(); it != sw->vlans().end(); ++it) {
            if (it.key() == 1)
                continue;
            out.open(QString("vlan %1").arg(it.key()));
            out.line(QString(" name %1").arg(it.value()));
            out.kept("!");
        }
    }
    for (const auto &iface : device.interfaces()) {
        // A port NetSim does not simulate (a console port) is not an IOS interface; one of a
        // module NetSim cannot simulate shows only the lines it was given, none of them owned.
        if (iface->media == PortMedia::Other) {
            if (iface->extraConfig.isEmpty())
                continue;
            out.kept(QString("interface %1").arg(iface->name));
            for (const QString &line : iface->extraConfig)
                out.kept(line);
            out.kept("!");
            continue;
        }
        out.open(QString("interface %1").arg(iface->name));
        if (!iface->description.isEmpty())
            out.line(QString(" description %1").arg(iface->description));
        if (iface->parent && iface->dot1q > 0)
            out.line(QString(" encapsulation dot1Q %1%2").arg(iface->dot1q).arg(iface->dot1qNative ? " native" : ""));
        if (iface->switchport) {
            if (iface->accessVlan != 1)
                out.line(QString(" switchport access vlan %1").arg(iface->accessVlan));
            if (iface->nativeVlan != 1)
                out.line(QString(" switchport trunk native vlan %1").arg(iface->nativeVlan));
            if (!iface->allowedVlans.isEmpty())
                out.line(QString(" switchport trunk allowed vlan %1").arg(vlanList(iface->allowedVlans)));
            if (iface->trunkEncapsulation)
                out.line(" switchport trunk encapsulation dot1q");
            if (iface->mode == SwitchportMode::Trunk)
                out.line(" switchport mode trunk");
            else if (iface->modeExplicit)
                out.line(" switchport mode access");
        } else {
            if (sw && !iface->isVirtual())
                out.line(" no switchport");
            if (iface->hasAddress)
                out.line(QString(" ip address %1 %2").arg(iface->address.toString(), iface->network().mask().toString()));
            else
                out.line(" no ip address");
            if (iface->hasHelper)
                out.line(QString(" ip helper-address %1").arg(iface->helperAddress.toString()));
        }
        if (iface->clockRate != 0)
            out.line(QString(" clock rate %1").arg(iface->clockRate));
        if (!iface->adminUp)
            out.line(" shutdown");
        else if (iface->noShutdownLine)
            out.silent(" no shutdown");
        for (const QString &line : iface->extraConfig) // kept, not simulated: at the end of the block
            out.kept(line);
        out.kept("!");
    }
    if (router) {
        for (const Route &route : router->staticRoutes()) {
            if (layer3) {
                out.global(QString("ip route %1 %2 %3")
                               .arg(route.network.address().toString(), route.network.mask().toString(),
                                    route.nextHop.toString()));
            } else {
                out.global(QString("ip default-gateway %1").arg(route.nextHop.toString()));
            }
        }
        if (!router->staticRoutes().empty())
            out.kept("!");
    }
    // Global lines NetSim keeps but does not simulate (NAT, OSPF, ACLs, ...), after its own.
    for (const QString &line : device.extraConfig)
        out.kept(line);
    if (!device.extraConfig.isEmpty() && device.extraConfig.last() != "!")
        out.kept("!");
}

// Devices with an IOS configuration NetSim generates: routers and switches.
bool hasIosConfig(const Device &device) { return dynamic_cast<const Router *>(&device) != nullptr; }

} // namespace

std::vector<ConfigBlock> ownedRunningConfig(const Device &device)
{
    if (!hasIosConfig(device))
        return {};
    Builder out;
    build(device, out);
    return out.blocks;
}

QString runningConfigText(const Device &device)
{
    Builder out;
    out.text = "Building configuration...\n\nCurrent configuration:\n!\n";
    if (hasIosConfig(device)) {
        build(device, out);
    } else {
        for (const QString &line : device.extraConfig)
            out.kept(line);
    }
    return out.text + "end\n";
}

} // namespace sim
