#pragma once

#include "core/device.h"

#include <QObject>
#include <QVariantList>

class TerminalObject;
class TopologyController;

// QML-facing view of one device: properties to display, setters that return an error
// string ("" on success) for inline validation, and the device's terminal.
class DeviceObject : public QObject {
    Q_OBJECT
    Q_PROPERTY(int deviceId READ deviceId CONSTANT)
    // Behavioural family: "pc" (any end device), "hub", "switch", "l3switch", "router", "accesspoint",
    // or "placeholder" (a Packet Tracer device NetSim keeps but does not simulate).
    Q_PROPERTY(QString kind READ kind CONSTANT)
    // Which picture to draw: pc | laptop | server | hub | switch | l3switch | router | accesspoint | placeholder.
    Q_PROPERTY(QString icon READ icon CONSTANT)
    Q_PROPERTY(QString model READ model CONSTANT) // a placeholder: Packet Tracer's model ("Cloud-PT")
    // Placeholder: "Not simulated yet: <Packet Tracer type> <model>"; "" for everything else.
    Q_PROPERTY(QString notSimulated READ notSimulated CONSTANT)
    Q_PROPERTY(bool canRoute READ canRoute CONSTANT)       // routers and layer 3 switches
    Q_PROPERTY(bool hasMacTable READ hasMacTable CONSTANT) // switches and layer 3 switches
    Q_PROPERTY(bool hasTerminal READ hasTerminal CONSTANT)
    // Switches (layer 2 and 3): VLAN database [{id, name, ports}] in VLAN order.
    Q_PROPERTY(bool hasVlans READ hasVlans CONSTANT)
    Q_PROPERTY(QVariantList vlans READ vlans NOTIFY changed)
    Q_PROPERTY(bool ipRouting READ ipRouting NOTIFY changed)
    // Wireless. On an access point: the network it offers. On a computer with a wireless
    // card: the network it wants to join. `wireless` is false for everything else.
    Q_PROPERTY(bool wireless READ wireless NOTIFY changed)
    Q_PROPERTY(QString ssid READ ssid NOTIFY changed)
    Q_PROPERTY(QString wirelessKey READ wirelessKey NOTIFY changed)
    Q_PROPERTY(qreal range READ range NOTIFY changed)            // access point only
    Q_PROPERTY(bool radioEnabled READ radioEnabled NOTIFY changed)
    // Access point: number of associated computers. Computer: 1 when associated.
    Q_PROPERTY(int wirelessClients READ wirelessClients NOTIFY changed)
    // Module slots: [{slot (index), label, module, moduleLabel, options: [{id, description}], required,
    // unsimulated}]. options are the offered modules (offeredModulesFor), plus a fitted module that is
    // not offered ("kept from the opened file"). A slot holding a module NetSim does not simulate has
    // unsimulated true, module its id ("" if unknown) and moduleLabel ("HWIC-4ESW (not simulated)",
    // "A module NetSim does not simulate"). Empty slots with no options are left out.
    Q_PROPERTY(QVariantList slots READ moduleSlots NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(qreal x READ x NOTIFY positionChanged)
    Q_PROPERTY(qreal y READ y NOTIFY positionChanged)
    Q_PROPERTY(QVariantList interfaces READ interfaces NOTIFY changed)
    Q_PROPERTY(QString gateway READ gateway NOTIFY changed)
    Q_PROPERTY(QVariantList routes READ routes NOTIFY changed)
    // DHCP client (computers): address from a server instead of a static one.
    Q_PROPERTY(bool dhcpClient READ dhcpClient NOTIFY changed)
    // idle | asking | bound | failed, and a sentence saying so.
    Q_PROPERTY(QString dhcpState READ dhcpState NOTIFY tablesChanged)
    Q_PROPERTY(QString dhcpStatus READ dhcpStatus NOTIFY tablesChanged)
    // DHCP server (routers, switches, the server device).
    Q_PROPERTY(bool hasDhcpServer READ hasDhcpServer CONSTANT)
    Q_PROPERTY(QVariantList dhcpPools READ dhcpPools NOTIFY changed)       // [{name, network, router, dns, summary}]
    Q_PROPERTY(QVariantList dhcpExcluded READ dhcpExcluded NOTIFY changed) // [{low, high, text}]
    Q_PROPERTY(QVariantList dhcpLeases READ dhcpLeases NOTIFY tablesChanged) // [{ip, mac, pool}]
    Q_PROPERTY(QVariantList arpTable READ arpTable NOTIFY tablesChanged)
    Q_PROPERTY(QVariantList macTable READ macTable NOTIFY tablesChanged)
    Q_PROPERTY(QObject *terminal READ terminal CONSTANT)

public:
    DeviceObject(sim::Device *device, TopologyController *controller);
    ~DeviceObject() override;

    int deviceId() const { return m_id; }
    QString kind() const;
    QString icon() const { return m_icon; }
    QString model() const { return m_model; }
    QString notSimulated() const { return m_notSimulated; }
    bool canRoute() const { return m_kind == "router" || m_kind == "l3switch"; }
    bool hasMacTable() const { return m_kind == "switch" || m_kind == "l3switch" || m_kind == "accesspoint"; }
    bool hasTerminal() const { return m_terminal != nullptr; }
    bool hasVlans() const { return m_kind == "switch" || m_kind == "l3switch"; }
    QVariantList vlans() const;
    bool ipRouting() const;
    bool wireless() const;
    QString ssid() const;
    QString wirelessKey() const;
    qreal range() const;
    bool radioEnabled() const;
    int wirelessClients() const;
    QVariantList moduleSlots() const;
    QString name() const;
    qreal x() const;
    qreal y() const;
    QVariantList interfaces() const;
    QString gateway() const;
    QVariantList routes() const;
    bool dhcpClient() const;
    QString dhcpState() const;
    QString dhcpStatus() const;
    bool hasDhcpServer() const;
    QVariantList dhcpPools() const;
    QVariantList dhcpExcluded() const;
    QVariantList dhcpLeases() const;
    QVariantList arpTable() const;
    QVariantList macTable() const;
    QObject *terminal() const;

    Q_INVOKABLE void setPosition(qreal x, qreal y);
    // Rejects only empty or over-long text; the IOS hostname is set from the console.
    Q_INVOKABLE QString setName(const QString &name);
    // Empty `ip` clears the address. `mask` accepts "/24", "24" or "255.255.255.0".
    Q_INVOKABLE QString setAddress(const QString &interfaceName, const QString &ip, const QString &mask);
    Q_INVOKABLE void setAdminUp(const QString &interfaceName, bool up);
    Q_INVOKABLE QString setGateway(const QString &text);
    Q_INVOKABLE QString addRoute(const QString &network, const QString &mask, const QString &nextHop);
    Q_INVOKABLE void removeRoute(int index);
    // Fits a module into a slot ("" empties it). Cables on the old module are unplugged.
    Q_INVOKABLE QString setModule(int slot, const QString &moduleId);
    // Layer 3 switch: switchport (bridged) or routed port, and the routing master switch.
    Q_INVOKABLE void setSwitchport(const QString &interfaceName, bool switchport);
    Q_INVOKABLE void setIpRouting(bool enabled);
    // ---- VLANs (all return "" or an error message) ----
    Q_INVOKABLE QString createVlan(const QString &id, const QString &name);
    Q_INVOKABLE QString removeVlan(int id);
    // mode: "access" | "trunk"
    Q_INVOKABLE void setPortMode(const QString &interfaceName, const QString &mode);
    Q_INVOKABLE QString setAccessVlan(const QString &interfaceName, const QString &vlan);
    Q_INVOKABLE QString setNativeVlan(const QString &interfaceName, const QString &vlan);
    // "all", or a list such as "10,20,30-35"
    Q_INVOKABLE QString setAllowedVlans(const QString &interfaceName, const QString &list);
    // Router: adds "<port>.<vlan>" tagged with that VLAN. Switch: adds "Vlan<n>".
    Q_INVOKABLE QString addSubinterface(const QString &parentName, const QString &vlan);
    Q_INVOKABLE QString addVlanInterface(const QString &vlan);
    Q_INVOKABLE void removeVirtualInterface(const QString &interfaceName);
    // ---- DHCP ----
    Q_INVOKABLE void setDhcpClient(bool enabled);
    Q_INVOKABLE void renewDhcp();
    // Creates the pool, or changes the one with this name. Gateway and DNS may be empty.
    Q_INVOKABLE QString setDhcpPool(const QString &name, const QString &network, const QString &mask,
                                    const QString &gateway, const QString &dns);
    Q_INVOKABLE void removeDhcpPool(const QString &name);
    // Addresses the server must not hand out; an empty `high` excludes a single address.
    Q_INVOKABLE QString addDhcpExcluded(const QString &low, const QString &high);
    Q_INVOKABLE void removeDhcpExcluded(int index);
    // DHCP relay of a routed interface ("ip helper-address"); empty text turns it off.
    Q_INVOKABLE QString setHelperAddress(const QString &interfaceName, const QString &server);
    Q_INVOKABLE QString setWireless(const QString &ssid, const QString &key);
    Q_INVOKABLE void setRange(qreal range);
    Q_INVOKABLE void setRadioEnabled(bool enabled);
    Q_INVOKABLE void refreshTables() { emit tablesChanged(); }

    // Called by the controller just before the core device is destroyed.
    void detach();
    void notifyChanged() { emit changed(); }

signals:
    void changed();
    void positionChanged();
    void tablesChanged();

private:
    sim::Device *m_device; // null after detach()
    TopologyController *m_controller;
    int m_id;
    QString m_kind;
    QString m_icon;
    QString m_model;
    QString m_notSimulated;
    TerminalObject *m_terminal = nullptr;
};
