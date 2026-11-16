#include "testutil.h"

#include "core/multilayerswitch.h"
#include "core/pktfile.h"
#include "core/pktdocument.h"
#include "core/pktimport.h"
#include "core/placeholder.h"
#include "core/ptxml.h"

#include <QFile>
#include "core/twofish.h"

using namespace sim;
using namespace testutil;

// ---- builders for Packet Tracer style XML ----
static QString portXml(const QString &ip = {}, const QString &mask = {}, const QString &gateway = {}, bool dhcp = false)
{
    return QString("<PORT><TYPE>eCopperFastEthernet</TYPE><IP>%1</IP><SUBNET>%2</SUBNET><PORT_GATEWAY>%3</PORT_GATEWAY>"
                   "<PORT_DHCP_ENABLE>%4</PORT_DHCP_ENABLE></PORT>")
        .arg(ip, mask, gateway, dhcp ? "true" : "false");
}
static QString deviceXml(const QString &type, const QString &model, const QString &name, const QString &ref,
                         double x, double y, const QString &extra)
{
    return QString("<DEVICE><ENGINE><TYPE customModel=\"\" model=\"%2\">%1</TYPE><NAME translate=\"true\">%3</NAME>"
                   "<SAVE_REF_ID>%4</SAVE_REF_ID>%7</ENGINE>"
                   "<WORKSPACE><LOGICAL><X>%5</X><Y>%6</Y></LOGICAL></WORKSPACE></DEVICE>")
        .arg(type, model, name, ref).arg(x).arg(y).arg(extra);
}
// ---- ENGINE/MODULE trees ----
static QString portsXml(const QString &type, int count)
{
    QString xml;
    for (int i = 0; i < count; ++i)
        xml += QString("<PORT><TYPE>%1</TYPE><POWER>true</POWER></PORT>").arg(type);
    return xml;
}
// A removable slot, empty without a model.
static QString slotXml(const QString &slotType, const QString &model = {}, const QString &ports = {})
{
    if (model.isEmpty())
        return QString("<SLOT><TYPE>%1</TYPE></SLOT>").arg(slotType);
    return QString("<SLOT><TYPE>%1</TYPE><MODULE><TYPE>%1</TYPE><MODEL>%2</MODEL>%3</MODULE></SLOT>").arg(slotType, model, ports);
}
static QString moduleTreeXml(const QString &content)
{
    return "<MODULE><TYPE>eNonRemovableModule</TYPE><MODEL></MODEL>" + content + "</MODULE>";
}
// An 1841 as Packet Tracer saves it: the two card slots inside the chassis, then Fa0/0 and Fa0/1.
static QString tree1841(const QString &slot0, const QString &slot1)
{
    return moduleTreeXml(QString("<SLOT><TYPE>eNonRemovableModule</TYPE><MODULE><TYPE>eNonRemovableModule</TYPE>"
                                 "<MODEL></MODEL>%1%2%3</MODULE></SLOT>")
                             .arg(slot0, slot1, portsXml("eCopperFastEthernet", 2)));
}
static QString wic2t() { return slotXml("eInterfaceCard", "WIC-2T", portsXml("eSmartSerial", 2)); }
static QString hwic4esw() { return slotXml("eInterfaceCard", "HWIC-4ESW", portsXml("eCopperFastEthernet", 4)); }

static QString hostXml(const QString &type, const QString &model, const QString &name, const QString &ref,
                       const QString &ip, const QString &mask, const QString &gateway, bool dhcp = false)
{
    // The computer's network card, fitted in its first slot as Packet Tracer does.
    const DeviceModel *catalogModel = findModel(model);
    const QString slotType = catalogModel ? catalogModel->moduleSlots[0].ptType : QString("ePtHostModule");
    const QString card = catalogModel ? catalogModel->defaultModules[0] : QString("PT-HOST-NM-1CFE");
    return deviceXml(type, model, name, ref, 100, 200,
                     moduleTreeXml(slotXml(slotType, card, portXml(ip, mask, gateway, dhcp)))
                         + QString("<GATEWAY>%1</GATEWAY>").arg(gateway));
}
static QString configXml(const QStringList &lines)
{
    QString xml = "<RUNNINGCONFIG>";
    for (const QString &line : lines)
        xml += "<LINE>" + line.toHtmlEscaped() + "</LINE>";
    return xml + "</RUNNINGCONFIG>";
}
static QString linkXml(const QString &medium, const QString &kind, const QString &from, const QString &fromPort,
                       const QString &to, const QString &toPort)
{
    return QString("<LINK><TYPE>%1</TYPE><CABLE><FROM>%3</FROM><PORT>%4</PORT><TO>%5</TO><PORT>%6</PORT>"
                   "<TYPE>%2</TYPE></CABLE></LINK>")
        .arg(medium, kind, from, fromPort, to, toPort);
}
static QByteArray documentXml(const QStringList &devices, const QStringList &links, const QString &extra = {})
{
    return QString("<PACKETTRACER5><VERSION>9.0.1.0858</VERSION><NETWORK><DEVICES>%1</DEVICES><LINKS>%2</LINKS></NETWORK>%3"
                   "</PACKETTRACER5>")
        .arg(devices.join(""), links.join(""), extra)
        .toUtf8();
}
static Device *named(Topology &t, const QString &hostname)
{
    for (const auto &d : t.devices()) {
        if (d->name == hostname)
            return d.get();
    }
    return nullptr;
}
static int pings(Topology &t, Device *from, const char *target)
{
    PingProcess ping(ipHostOf(*from), ip(target), 4);
    int received = -1;
    ping.onFinished = [&](int, int r, Time, Time, Time) { received = r; };
    ping.start();
    t.sim().runUntilIdle();
    return received;
}

// ---- wireless settings as Packet Tracer saves them: ENGINE/WIRELESS_SERVER (access point) and
// ENGINE/WIRELESS_CLIENT (a computer's card), settings in WIRELESS_COMMON ----
static QString wirelessCommon(const QString &ssid, const QString &auth, const QString &key = {})
{
    // WPA2-PSK = AUTHEN_TYPE 4 / ENCRYPT_TYPE 4 (AES), key in WEP_PROCESS/KEY; open = 0 / 0, no WEP_PROCESS.
    const QString encrypt = auth == "0" ? "0" : "4";
    const QString keys = key.isEmpty() ? QString()
                                       : QString("<WEP_PROCESS><KEY>%1</KEY><USERID></USERID><PASSWORD></PASSWORD>"
                                                 "<ENCRYPTION>%2</ENCRYPTION></WEP_PROCESS>").arg(key, encrypt);
    return QString("<WIRELESS_COMMON><NETWORK_MODE>7</NETWORK_MODE><SSID>%1</SSID><ENCRYPT_TYPE>%3</ENCRYPT_TYPE>"
                   "<AUTHEN_TYPE>%2</AUTHEN_TYPE><RADIO_BAND>0</RADIO_BAND><STANDARD_CHANNEL>0</STANDARD_CHANNEL>%4"
                   "<STANDARD_CHANNEL5G>112</STANDARD_CHANNEL5G></WIRELESS_COMMON>")
        .arg(ssid, auth, encrypt, keys);
}
static QString accessPointXml(const QString &name, const QString &ref, const QString &ssid, const QString &auth, const QString &key = {})
{
    return deviceXml("AccessPoint", "AccessPoint-PT", name, ref, 0, 0,
                     moduleTreeXml(slotXml("ePtRepeaterModule", "PT-REPEATER-NM-1CFE", portsXml("eCopperFastEthernet", 1))
                                   + slotXml("eNonRemovableModule", "", "")
                                   + portsXml("eAccessPointWirelessG", 1))
                         + "<WIRELESS_SERVER>" + wirelessCommon(ssid, auth, key) + "<SSID_BROADCAST_ENABLED>1</SSID_BROADCAST_ENABLED>"
                           "</WIRELESS_SERVER>");
}
static QString laptopXml(const QString &name, const QString &ref, const QString &ssid, const QString &auth, const QString &key = {})
{
    const QString profile = QString("<WIRELESS_PROFILE><NAME>Default</NAME><SSID>%1</SSID><AUTHEN_TYPE>%2</AUTHEN_TYPE>"
                                    "<ENCRYPT_TYPE>%3</ENCRYPT_TYPE><WEP_KEY>%4</WEP_KEY></WIRELESS_PROFILE>")
                                .arg(ssid, auth, auth == "0" ? "0" : "4", key);
    return deviceXml("Laptop", "Laptop-PT", name, ref, 0, 0,
                     moduleTreeXml(slotXml("ePtLaptopModule", "PT-LAPTOP-NM-1W", portsXml("eHostWirelessG", 1)))
                         + "<WIRELESS_CLIENT>" + wirelessCommon(ssid, auth, key) + "<PROFILES>" + profile + "</PROFILES><CURRENT_PROFILE>"
                         + profile + "</CURRENT_PROFILE></WIRELESS_CLIENT>");
}

// The network from the bug report: two LANs behind two 8200 routers.
static QByteArray twoLanDocument()
{
    const QStringList boilerplate = {"!", "version 17.6.3", "no service password-encryption", "hostname Router", "ip cef",
                                     "no ipv6 cef", "spanning-tree mode pvst"};
    const QStringList tail = {"ip classless", "ip flow-export version 9", "line con 0", "line vty 0 4", " login", "end"};
    const QStringList r0 = boilerplate + QStringList{
        "interface GigabitEthernet0/0/0", " ip address 10.0.0.1 255.0.0.0", " duplex auto", " speed auto", "!",
        "interface GigabitEthernet0/0/1", " ip address 172.16.0.1 255.255.255.252", " duplex auto", "!",
        "interface GigabitEthernet0/0/2", " no ip address", " shutdown", "!",
        "interface Vlan1", " no ip address", " shutdown", "!",
        "ip route 192.168.0.0 255.255.255.0 172.16.0.2 "} + tail;
    const QStringList r1 = boilerplate + QStringList{
        "interface GigabitEthernet0/0/0", " ip address 172.16.0.2 255.255.255.252", "!",
        "interface GigabitEthernet0/0/1", " ip address 192.168.0.1 255.255.255.0", "!",
        "ip route 10.0.0.0 255.0.0.0 172.16.0.1 "} + tail;
    const QStringList sw = {"hostname Switch", "interface FastEthernet0/1", "!", "interface FastEthernet0/2", "!",
                            "interface Vlan1", " no ip address", " shutdown", "!", "end"};
    return documentXml(
        {deviceXml("Router", "PT8200", "Router0", "ref:r0", 487.5, 516, configXml(r0)),
         deviceXml("Power Distribution Device", "Power Distribution Device", "Power Distribution Device0", "ref:pdu", 3899, 3900, {}),
         deviceXml("Router", "PT8200", "Router1", "ref:r1", 743.5, 517, configXml(r1)),
         hostXml("Pc", "PC-PT", "PC0", "ref:pc0", "10.0.0.100", "255.0.0.0", "10.0.0.1"),
         hostXml("Pc", "PC-PT", "PC2", "ref:pc2", "192.168.0.100", "255.255.255.0", "192.168.0.1"),
         deviceXml("Switch", "2960-24TT", "Switch0", "ref:s0", 489, 393, configXml(sw)),
         deviceXml("Switch", "2960-24TT", "Switch1", "ref:s1", 751, 394, configXml(sw))},
        {linkXml("eCopper", "eStraightThrough", "ref:pc0", "FastEthernet0", "ref:s0", "FastEthernet0/1"),
         linkXml("eCopper", "eStraightThrough", "ref:s0", "FastEthernet0/2", "ref:r0", "GigabitEthernet0/0/0"),
         linkXml("eCopper", "eCrossOver", "ref:r0", "GigabitEthernet0/0/1", "ref:r1", "GigabitEthernet0/0/0"),
         linkXml("eCopper", "eStraightThrough", "ref:r1", "GigabitEthernet0/0/1", "ref:s1", "FastEthernet0/1"),
         linkXml("eCopper", "eStraightThrough", "ref:pc2", "FastEthernet0", "ref:s1", "FastEthernet0/2")});
}

class TestPkt : public QObject {
    Q_OBJECT
private slots:
    void twofishTestVectors()
    {
        // From the Twofish specification (128-bit key, ECB).
        std::array<quint8, 16> key{};
        quint8 block[16] = {}, out[16];
        Twofish(key).encryptBlock(block, out);
        QCOMPARE(QByteArray(reinterpret_cast<char *>(out), 16).toHex().toUpper(),
                 QByteArray("9F589F5CF6122C32B6BFEC2F2AE8C35A"));
        // Second iteration of the spec's chained test: key = 0, plaintext = previous ciphertext.
        Twofish(key).encryptBlock(out, block);
        QCOMPARE(QByteArray(reinterpret_cast<char *>(block), 16).toHex().toUpper(),
                 QByteArray("D491DB16E7B1C39E86CB086B789F5419"));
    }
    void eaxRoundTripAndTamper()
    {
        const Twofish cipher(std::array<quint8, 16>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16});
        const QByteArray nonce("0123456789abcdef");
        for (int size : {0, 1, 15, 16, 17, 31, 32, 33, 1000}) {
            QByteArray plain(size, '\0');
            for (int i = 0; i < size; ++i)
                plain[i] = char(i * 7 + 3);
            QByteArray sealed = eaxEncrypt(cipher, nonce, plain);
            QCOMPARE(sealed.size(), size + 16);
            if (size > 0)
                QVERIFY(sealed.left(size) != plain);
            QByteArray opened;
            QVERIFY(eaxDecrypt(cipher, nonce, sealed, &opened));
            QCOMPARE(opened, plain);
            sealed[size / 2] = char(sealed[size / 2] ^ 1);
            QByteArray rejected("untouched");
            QVERIFY(!eaxDecrypt(cipher, nonce, sealed, &rejected));
            QCOMPARE(rejected, QByteArray("untouched"));
        }
        QByteArray out;
        QVERIFY(!eaxDecrypt(cipher, nonce, QByteArray("short"), &out));
    }
    void containerRoundTrip()
    {
        const QByteArray xml = "<PACKETTRACER5>\n <VERSION>9.0.1.0858</VERSION>\n" + QByteArray(5000, 'x') + "</PACKETTRACER5>";
        const QByteArray file = encodePktFile(xml);
        QVERIFY(!file.contains("PACKETTRACER"));
        QByteArray decoded;
        const Result r = decodePktFile(file, &decoded);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(decoded, xml);
    }
    void oldUnencryptedFormat()
    {
        // Packet Tracer 5/6: XOR with (length - index) over qCompress data.
        const QByteArray xml = "<PACKETTRACER5><VERSION>5.3.0.0088</VERSION></PACKETTRACER5>";
        QByteArray file = qCompress(xml);
        for (qsizetype i = 0; i < file.size(); ++i)
            file[i] = char(quint8(file[i]) ^ quint8(file.size() - i));
        QByteArray decoded;
        QVERIFY(decodePktFile(file, &decoded).ok);
        QCOMPARE(decoded, xml);
    }
    void rejectsOtherFiles()
    {
        QByteArray xml("keep");
        QCOMPARE(decodePktFile(QByteArray(), &xml).error, QString("Not a Packet Tracer file"));
        QCOMPARE(decodePktFile(QByteArray("{\"version\":2,\"devices\":[],\"links\":[]}"), &xml).error,
                 QString("Not a Packet Tracer file, or a version that is not supported"));
        QByteArray noise(4096, '\0');
        for (int i = 0; i < noise.size(); ++i)
            noise[i] = char((i * 2654435761u) >> 13);
        QVERIFY(!decodePktFile(noise, &xml).ok);
        // A valid file with one flipped byte fails authentication instead of yielding garbage.
        QByteArray file = encodePktFile("<PACKETTRACER5></PACKETTRACER5>");
        file[file.size() / 2] = char(file[file.size() / 2] ^ 0x40);
        QVERIFY(!decodePktFile(file, &xml).ok);
        QCOMPARE(xml, QByteArray("keep"));
    }
    void importsTwoLanNetwork()
    {
        Topology t;
        const PktImport result = importPacketTracerFile(encodePktFile(twoLanDocument()), t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings, QStringList());
        QCOMPARE(result.packetTracerVersion, QString("9.0.1.0858"));
        QCOMPARE(t.devices().size(), size_t(6)); // the power distribution unit is not a network device
        QCOMPARE(t.links().size(), size_t(5));

        Device *r0 = named(t, "Router0");
        QVERIFY(r0);
        // Names are kept exactly, including ones that match an automatic name.
        for (const char *name : {"Router1", "PC0", "PC2", "Switch0", "Switch1"})
            QVERIFY2(named(t, name), name);
        QCOMPARE(r0->model().id, QString("PT8200"));
        QCOMPARE(r0->x, 487.5 * 1.5); // layout is spread out by a fixed factor
        QCOMPARE(r0->y, 516.0 * 1.5);
        Interface *lan = r0->interface("GigabitEthernet0/0/0");
        QCOMPARE(lan->address, ip("10.0.0.1"));
        QCOMPARE(lan->prefix, 8);
        QVERIFY(lan->adminUp);                                        // no "shutdown" line
        QVERIFY(!r0->interface("GigabitEthernet0/0/2")->adminUp);     // explicit shutdown
        QCOMPARE(int(static_cast<Router *>(r0)->staticRoutes().size()), 1);
        QCOMPARE(static_cast<Router *>(r0)->staticRoutes()[0].nextHop, ip("172.16.0.2"));

        Pc *pc0 = static_cast<Pc *>(named(t, "PC0"));
        QCOMPARE(pc0->nic().address, ip("10.0.0.100"));
        QCOMPARE(pc0->gateway, ip("10.0.0.1"));
        QCOMPARE(r0->interface("GigabitEthernet0/0/1")->link->type, CableType::CopperCross);
        for (const auto &l : t.links())
            QVERIFY(l->compatible());
        QVERIFY(t.diagnostics().empty());

        // The imported network works: ping across both routers.
        QCOMPARE(pings(t, pc0, "192.168.0.100"), 4);
    }
    void displayNamesAreKeptVerbatim()
    {
        const QStringList config = {"hostname Router", "interface GigabitEthernet0/0", " ip address 10.0.0.1 255.255.255.0", "end"};
        const QByteArray xml = documentXml(
            {deviceXml("Router", "2911", "ISP ROUTER", "r1", 0, 0, configXml(config)),
             deviceXml("Router", "2911", "B\u00fcro &amp; Lager", "r2", 0, 0, configXml(config)),
             hostXml("Pc", "PC-PT", "PC", "p1", "", "", ""),
             hostXml("Pc", "PC-PT", "PC", "p2", "", "", "")},
            {}, "");
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QStringList names, hostnames;
        for (const auto &d : t.devices()) {
            names << d->name;
            hostnames << d->hostname;
        }
        QCOMPARE(names, (QStringList{"ISP ROUTER", QString::fromUtf8("B\u00fcro & Lager"), "PC", "PC"}));
        QCOMPARE(hostnames, (QStringList{"Router", "Router", "PC", "PC"}));
    }
    void unsupportedContentIsReported()
    {
        const QStringList routerConfig = {
            "hostname R", "ip dhcp excluded-address 10.0.0.1 10.0.0.9", "ip dhcp excluded-address 10.0.0.20",
            "ip dhcp pool LAN", " network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1", " dns-server 8.8.8.8", " domain-name x.test",
            "ip dhcp pool BROKEN", " network 10.0.0.0 255.255.255.128",
            "interface GigabitEthernet0/0", " ip address 10.0.0.1 255.255.255.0", " ip nat inside", " ip helper-address 10.9.9.2", "!",
            "interface GigabitEthernet0/0.10", " encapsulation dot1Q 10", " ip address 10.0.10.1 255.255.255.0", "!",
            "interface Serial0/1/0", " ip address 10.9.9.1 255.255.255.252", " clock rate 64000", "!",
            "interface GigabitEthernet0/1", " ip address dhcp", "!",
            "interface TenGigabitEthernet9/9", " ip address 1.1.1.1 255.255.255.0", "!",
            "router ospf 1", " network 10.0.0.0 0.0.0.255 area 0", "router rip", "ip route 0.0.0.0 0.0.0.0 Serial0/1/0",
            "ip route 172.16.0.0 255.255.0.0 10.0.0.2 5", "ip route 172.17.0.0 255.255.0.0 10.0.0.2 ", "access-list 1 permit any",
            "end"};
        const QStringList switchConfig = {"interface FastEthernet0/1", " switchport access vlan 10", "!",
                                          "interface FastEthernet0/2", " switchport access vlan 1", "!",
                                          "interface Vlan1", " ip address 10.0.0.2 255.255.255.0", "end"};
        const QByteArray xml = documentXml(
            {deviceXml("Router", "2911", "Edge Router", "r", 0, 0, configXml(routerConfig)),
             deviceXml("Switch", "2960-24TT", "9th floor", "s", 0, 0, configXml(switchConfig)),
             deviceXml("Switch", "2960-24TT", "9th floor", "s2", 0, 0, {}),
             hostXml("Pc", "PC-PT", "PC0", "p", "", "", "", true),
             hostXml("Laptop", "Laptop-PT", "Lap", "l", "10.0.0.300", "255.255.255.0", "nonsense"),
             deviceXml("Cloud", "Cloud-PT", "Internet", "c", 0, 0, {}),
             deviceXml("Router", "ISR9999", "Mystery", "m", 0, 0, configXml({"interface GigabitEthernet0/0", " ip address 10.5.5.1 255.255.255.0"}))},
            {linkXml("eConsole", "eConsole", "p", "RS 232", "r", "Console"),
             linkXml("eSerial", "eSerialDCE", "r", "Serial0/1/0", "m", "Serial0/0/0"),
             linkXml("eCopper", "eStraightThrough", "p", "FastEthernet0", "c", "Ethernet6"),
             linkXml("eCopper", "eStraightThrough", "l", "FastEthernet0", "s", "FastEthernet0/1"),
             linkXml("eCopper", "eStraightThrough", "s", "FastEthernet0/99", "r", "GigabitEthernet0/0")},
            "<RECTANGLES><RECTANGLE/><RECTANGLE/></RECTANGLES><ELLIPSES><ELLIPSE/></ELLIPSES>");
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        const QString all = result.warnings.join("\n");

        // Names are kept as they are, duplicates included; the hostname comes from the config.
        QVERIFY(named(t, "Edge Router"));
        QCOMPARE(named(t, "Edge Router")->hostname, QString("R"));
        QVERIFY(named(t, "9th floor"));
        int ninth = 0;
        for (const auto &d : t.devices())
            ninth += d->name == "9th floor";
        QCOMPARE(ninth, 2);
        // Devices NetSim does not simulate are kept as placeholders.
        QCOMPARE(named(t, "Internet")->kind(), DeviceKind::Placeholder);
        QCOMPARE(named(t, "Mystery")->kind(), DeviceKind::Placeholder);

        Router *r = static_cast<Router *>(named(t, "Edge Router"));
        QCOMPARE(r->interface("GigabitEthernet0/0")->address, ip("10.0.0.1"));
        // The serial module was fitted because the configuration uses its port.
        QCOMPARE(r->moduleInSlot(1), QString("HWIC-2T"));
        QCOMPARE(r->interface("Serial0/1/0")->address, ip("10.9.9.1"));
        QCOMPARE(r->interface("Serial0/1/0")->clockRate, quint32(64000));
        // The next-hop route; the interface route is reported, the floating one (distance 5) kept.
        QCOMPARE(int(r->staticRoutes().size()), 1);
        QCOMPARE(r->staticRoutes()[0].network.toString(), QString("172.17.0.0/16"));
        QVERIFY(r->extraConfig.contains("ip route 172.16.0.0 255.255.0.0 10.0.0.2 5"));

        for (const char *expected : {"Edge Router uses NAT, which NetSim keeps but does not simulate yet",
                                     "Edge Router uses dynamic routing, which NetSim keeps but does not simulate yet",
                                     "Edge Router uses access lists, which NetSim keeps but does not simulate yet",
                                     "Internet is a Cloud-PT, which NetSim keeps but does not simulate yet",
                                     "Mystery is a ISR9999, which NetSim keeps but does not simulate yet",
                                     "Edge Router GigabitEthernet0/1 gets its address by DHCP",
                                     "Edge Router: interface TenGigabitEthernet9/9 does not exist on a 2911",
                                     "route \"ip route 0.0.0.0 0.0.0.0 Serial0/1/0\" could not be imported",
                                     "route \"ip route 172.16.0.0 255.255.0.0 10.0.0.2 5\" is kept but not simulated",
                                     "Edge Router: DHCP pool BROKEN: \"network 10.0.0.0 255.255.255.128\" could not be applied",
                                     "Lap: address 10.0.0.300 255.255.255.0 could not be applied",
                                     "Lap: gateway nonsense could not be applied",
                                     "The console cable between PC0 RS 232 and Edge Router Console is kept but not simulated yet",
                                     "The copper cable between 9th floor FastEthernet0/99 and Edge Router GigabitEthernet0/0 is kept but not simulated yet",
                                     "3 drawing(s) on the workspace were not imported"})
            QVERIFY2(all.contains(expected), qPrintable(QString("missing: %1\n---\n%2").arg(expected, all)));
        QCOMPARE(all.count("uses dynamic routing"), 1); // reported once, not per line
        QVERIFY2(!all.contains("ignored"), qPrintable(all));
        // What NetSim does not apply is kept, in file order: on the interface or on the device.
        QCOMPARE(r->interface("GigabitEthernet0/0")->extraConfig, QStringList({" ip nat inside"}));
        QCOMPARE(r->interface("GigabitEthernet0/1")->extraConfig, QStringList({" ip address dhcp"}));
        QCOMPARE(r->extraConfig,
                 QStringList({"ip dhcp pool LAN", " domain-name x.test", "ip dhcp pool BROKEN", " network 10.0.0.0 255.255.255.128", "!",
                              "interface TenGigabitEthernet9/9", " ip address 1.1.1.1 255.255.255.0", "!",
                              "router ospf 1", " network 10.0.0.0 0.0.0.255 area 0", "router rip",
                              "ip route 0.0.0.0 0.0.0.0 Serial0/1/0", "ip route 172.16.0.0 255.255.0.0 10.0.0.2 5",
                              "access-list 1 permit any"}));
        // The cables are all there; the ones NetSim cannot simulate as placeholder cables.
        QCOMPARE(t.links().size(), size_t(5));
        const Link *console = r->interface("Console")->link;
        QVERIFY(console);
        QCOMPARE(console->type, CableType::Placeholder);
        QCOMPARE(console->ptMedium, QString("eConsole"));
        QCOMPARE(r->interface("Console")->peer(), named(t, "PC0")->interface("RS 232"));
        QCOMPARE(named(t, "PC0")->interface("RS 232")->media, PortMedia::Other);
        QCOMPARE(r->interface("Serial0/1/0")->link->type, CableType::Placeholder); // to the placeholder
        QCOMPARE(named(t, "Mystery")->interface("Serial0/0/0")->peer(), r->interface("Serial0/1/0"));
        // DHCP is carried over: the client, the server's pools and exclusions, and the relay.
        QVERIFY2(!all.contains("PC0 gets"), qPrintable(all));
        QVERIFY(static_cast<Pc *>(named(t, "PC0"))->dhcpEnabled());
        const DhcpPool *lan = r->dhcpServer().pool("LAN");
        QVERIFY(lan && lan->hasNetwork);
        QCOMPARE(lan->network.toString(), QString("10.0.0.0/24"));
        QCOMPARE(lan->defaultRouter, ip("10.0.0.1"));
        QCOMPARE(lan->dnsServer, ip("8.8.8.8"));
        QCOMPARE(int(r->dhcpServer().excluded().size()), 2);
        QCOMPARE(r->dhcpServer().excluded()[1].high, ip("10.0.0.20"));
        QCOMPARE(r->interface("GigabitEthernet0/0")->helperAddress, ip("10.9.9.2"));
        // VLAN settings are carried over, not reported.
        QVERIFY2(!all.contains("VLAN"), qPrintable(all));
        Interface *sub = r->interface("GigabitEthernet0/0.10");
        QVERIFY(sub);
        QCOMPARE(sub->dot1q, 10);
        QCOMPARE(sub->address, ip("10.0.10.1"));
        auto *floor = static_cast<Switch *>(named(t, "9th floor"));
        QCOMPARE(floor->interface("FastEthernet0/1")->accessVlan, 10);
        QCOMPARE(floor->interface("FastEthernet0/2")->accessVlan, 1);
        QCOMPARE(floor->vlanInterfaceFor(1)->address, ip("10.0.0.2"));
        QVERIFY(named(t, "Lap")->interfaces()[0]->link != nullptr);
    }
    // The user's routers: an 1841 with a serial card and an EtherSwitch card NetSim cannot simulate.
    void catalogModelKeepsItsModulesAndPorts()
    {
        const QStringList edge = {"!", "version 12.4", "hostname Edge", "!",
                                  "interface FastEthernet0/0", " ip address 192.168.1.1 255.255.255.0", " duplex auto", "!",
                                  "interface FastEthernet0/1", " no ip address", " shutdown", "!",
                                  "interface Serial0/0/0", " ip address 10.1.1.1 255.255.255.252", " ip nat inside", " clock rate 64000", "!",
                                  "interface Serial0/0/1", " no ip address", " shutdown", "!",
                                  "interface FastEthernet0/1/0", " switchport access vlan 10", " switchport mode access", "!",
                                  "interface Vlan1", " no ip address", " shutdown", "!",
                                  "ip nat inside source list 1 interface Serial0/0/0 overload",
                                  "ip route 0.0.0.0 0.0.0.0 10.1.1.2", "!",
                                  "access-list 1 permit 192.168.1.0 0.0.0.255", "!", "line con 0", "!", "end"};
        const QStringList far = {"hostname Far", "interface Serial0/0/0", " ip address 10.1.1.2 255.255.255.252", "!",
                                 "ip route 192.168.1.0 255.255.255.0 10.1.1.1", "end"};
        const QByteArray xml = documentXml(
            {deviceXml("Router", "1841", "Edge Router", "e", 0, 0, tree1841(wic2t(), hwic4esw()) + configXml(edge)),
             deviceXml("Router", "1841", "Far", "f", 0, 0, tree1841(wic2t(), slotXml("eInterfaceCard")) + configXml(far)),
             deviceXml("Switch", "2950-24", "Floor", "s", 0, 0, {}),
             hostXml("Pc", "PC-PT", "LAN", "l", "192.168.1.10", "255.255.255.0", "192.168.1.1"),
             hostXml("Pc", "PC-PT", "Desk", "d", "", "", "")},
            {linkXml("eSerial", "", "e", "Serial0/0/0", "f", "Serial0/0/0"),
             linkXml("eCopper", "eStraightThrough", "e", "FastEthernet0/0", "s", "FastEthernet0/1"),
             linkXml("eCopper", "eStraightThrough", "l", "FastEthernet0", "s", "FastEthernet0/2"),
             linkXml("eCopper", "eStraightThrough", "d", "FastEthernet0", "e", "FastEthernet0/1/0")});
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings, QStringList({"Edge Router has a HWIC-4ESW module, which NetSim keeps but does not simulate yet",
                                               "Edge Router uses NAT, which NetSim keeps but does not simulate yet",
                                               "Edge Router uses access lists, which NetSim keeps but does not simulate yet"}));

        Router *r = dynamic_cast<Router *>(named(t, "Edge Router"));
        QVERIFY(r);
        QCOMPARE(r->model().id, QString("1841"));
        QCOMPARE(r->hostname, QString("Edge"));
        QCOMPARE(r->moduleInSlot(0), QString("WIC-2T"));
        QCOMPARE(r->moduleInSlot(1), QString()); // not simulated: its ports are kept instead
        QStringList ports;
        for (const auto &i : r->interfaces())
            ports << i->name;
        QCOMPARE(ports, QStringList({"FastEthernet0/0", "FastEthernet0/1", "Serial0/0/0", "Serial0/0/1", "FastEthernet0/1/0",
                                     "FastEthernet0/1/1", "FastEthernet0/1/2", "FastEthernet0/1/3"}));

        Interface *serial = r->interface("Serial0/0/0");
        QCOMPARE(serial->address, ip("10.1.1.1"));
        QCOMPARE(serial->prefix, 30);
        QCOMPARE(serial->clockRate, quint32(64000));
        QCOMPARE(serial->extraConfig, QStringList({" ip nat inside"}));
        QCOMPARE(serial->link->type, CableType::Serial);
        QCOMPARE(serial->peer(), named(t, "Far")->interface("Serial0/0/0"));
        Interface *lan = r->interface("FastEthernet0/0");
        QCOMPARE(lan->extraConfig, QStringList({" duplex auto"}));
        QCOMPARE(lan->link->type, CableType::CopperStraight);
        QCOMPARE(lan->peer(), named(t, "Floor")->interface("FastEthernet0/1"));
        QVERIFY(!r->interface("FastEthernet0/1")->adminUp);

        Interface *esw = r->interface("FastEthernet0/1/0");
        QCOMPARE(esw->media, PortMedia::Other);
        QCOMPARE(esw->ptType, QString("eCopperFastEthernet"));
        QCOMPARE(esw->slot, 1);
        QCOMPARE(esw->extraConfig, QStringList({" switchport access vlan 10", " switchport mode access"}));
        QCOMPARE(esw->link->type, CableType::Placeholder);
        QCOMPARE(esw->link->ptMedium, QString("eCopper"));
        QCOMPARE(esw->link->ptCableType, QString("eStraightThrough"));
        QCOMPARE(r->extraConfig, QStringList({"version 12.4", "!", "interface Vlan1", " no ip address", " shutdown", "!",
                                              "ip nat inside source list 1 interface Serial0/0/0 overload", "!",
                                              "access-list 1 permit 192.168.1.0 0.0.0.255", "!", "line con 0", "!"}));
        QCOMPARE(t.links().size(), size_t(4));
        // Routing works on the ports NetSim simulates.
        QCOMPARE(pings(t, named(t, "LAN"), "10.1.1.2"), 4);
    }
    void unsimulatedDevicesAreKept()
    {
        const QByteArray xml = documentXml(
            {deviceXml("Cloud", "Cloud-PT", "Internet", "c", 10, 20, {}),
             hostXml("Pc", "PC-PT", "PC0", "p", "", "", ""),
             hostXml("Pc", "PC-PT", "PC1", "p1", "", "", ""),
             deviceXml("Router", "2911", "R", "r", 0, 0, configXml({"hostname R", "end"})),
             // A router whose port names are not all known: a placeholder with the ports of its tree.
             deviceXml("Router", "IR1101", "Field", "i", 0, 0,
                       moduleTreeXml(portsXml("eCopperGigabitEthernet", 1) + portsXml("eCopperFastEthernet", 4))
                           + configXml({"hostname Gate", "interface GigabitEthernet0/0/0", " ip address 10.5.5.1 255.255.255.0", "!", "end"}))},
            {linkXml("eCopper", "eStraightThrough", "p1", "FastEthernet0", "c", "Ethernet6"),
             linkXml("eConsole", "eRollOver", "p", "RS 232", "r", "Console"),
             linkXml("eCopper", "eStraightThrough", "r", "GigabitEthernet0/1", "i", "GigabitEthernet0/0/0"),
             linkXml("eConsole", "eRollOver", "r", "Aux", "i", "Console")});
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings,
                 QStringList({"Internet is a Cloud-PT, which NetSim keeps but does not simulate yet",
                              "Field is a IR1101, which NetSim keeps but does not simulate yet",
                              "The console cable between PC0 RS 232 and R Console is kept but not simulated yet",
                              "The console cable between R Aux and Field Console is kept but not simulated yet"}));
        QCOMPARE(t.devices().size(), size_t(5));
        QCOMPARE(t.links().size(), size_t(4));

        auto *cloud = dynamic_cast<PlaceholderDevice *>(named(t, "Internet"));
        QVERIFY(cloud);
        QCOMPARE(cloud->ptType, QString("Cloud"));
        QCOMPARE(cloud->ptModel, QString("Cloud-PT"));
        QCOMPARE(cloud->x, 15.0);
        QCOMPARE(cloud->interfaces().size(), size_t(1));
        Interface *ethernet = cloud->interface("Ethernet6");
        QVERIFY(ethernet);
        QCOMPARE(ethernet->media, PortMedia::Other);
        QCOMPARE(ethernet->link->type, CableType::Placeholder);
        QCOMPARE(ethernet->link->ptMedium, QString("eCopper"));
        QCOMPARE(ethernet->link->ptCableType, QString("eStraightThrough"));
        QCOMPARE(ethernet->peer(), &static_cast<Pc *>(named(t, "PC1"))->nic());

        Interface *rs232 = named(t, "PC0")->interface("RS 232");
        Interface *console = named(t, "R")->interface("Console");
        QVERIFY(rs232 && console);
        QCOMPARE(rs232->media, PortMedia::Other);
        QCOMPARE(console->media, PortMedia::Other);
        QCOMPARE(console->link->type, CableType::Placeholder);
        QCOMPARE(console->link->ptMedium, QString("eConsole"));
        QCOMPARE(console->link->ptCableType, QString("eRollOver"));
        QCOMPARE(console->peer(), rs232);

        auto *field = dynamic_cast<PlaceholderDevice *>(named(t, "Field"));
        QVERIFY(field);
        QCOMPARE(field->ptType, QString("Router"));
        QCOMPARE(field->ptModel, QString("IR1101"));
        QCOMPARE(field->hostname, QString("Gate"));
        QStringList ports;
        for (const auto &i : field->interfaces())
            ports << i->name;
        QCOMPARE(ports, QStringList({"GigabitEthernet0/0/0", "FastEthernet0/0/1", "FastEthernet0/0/2", "FastEthernet0/0/3",
                                     "FastEthernet0/0/4", "Console"}));
        QCOMPARE(field->interface("FastEthernet0/0/1")->ptType, QString("eCopperFastEthernet"));
        QCOMPARE(field->interface("GigabitEthernet0/0/0")->link->type, CableType::Placeholder);
        QCOMPARE(field->extraConfig, QStringList({"interface GigabitEthernet0/0/0", " ip address 10.5.5.1 255.255.255.0", "!"}));
    }
    void documentIsKept()
    {
        const QByteArray xml = twoLanDocument();
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QVERIFY(result.document);
        const PktDocument &doc = *result.document;
        QCOMPARE(doc.majorVersion, 9);
        // The whole file, untouched.
        QString error;
        const auto original = ptxml::parse(xml, &error);
        QCOMPARE(ptxml::write(*doc.root), ptxml::write(*original));

        QCOMPARE(doc.deviceRef.size(), qsizetype(t.devices().size()));
        for (const auto &d : t.devices()) {
            QVERIFY2(doc.deviceRef.contains(d->id()), qPrintable(d->name));
            const ptxml::Element *element = doc.device(doc.deviceRef.value(d->id()));
            QVERIFY2(element, qPrintable(d->name));
            QCOMPARE(element->name, QString("DEVICE"));
            QCOMPARE(element->child(u"ENGINE")->textOf(u"NAME"), d->name);
        }
        QCOMPARE(doc.deviceRef.value(named(t, "Router0")->id()), QString("ref:r0"));
        QVERIFY(doc.device("ref:pdu")); // furniture stays in the file, but not in NetSim
        QVERIFY(!doc.deviceRef.values().contains("ref:pdu"));
        QVERIFY(!doc.device("nonsense"));

        QCOMPARE(doc.linkKey.size(), qsizetype(t.links().size()));
        for (const auto &l : t.links()) {
            QVERIFY(doc.linkKey.contains(l->id));
            const ptxml::Element *element = doc.link(doc.linkKey.value(l->id));
            QVERIFY(element);
            QCOMPARE(element->name, QString("LINK"));
        }
        const Link *first = static_cast<Pc *>(named(t, "PC0"))->nic().link;
        const PtLinkKey expected{"ref:pc0", "FastEthernet0", "ref:s0", "FastEthernet0/1"};
        QVERIFY(doc.linkKey.value(first->id) == expected);
        QVERIFY(!doc.link({"ref:pc0", "FastEthernet0", "ref:s1", "FastEthernet0/1"}));

        // A copy is independent of the original.
        const std::unique_ptr<PktDocument> copy = doc.clone();
        QVERIFY(copy->root.get() != doc.root.get());
        QCOMPARE(ptxml::write(*copy->root), ptxml::write(*doc.root));
        QCOMPARE(copy->majorVersion, 9);
        QCOMPARE(copy->deviceRef, doc.deviceRef);
        QCOMPARE(copy->linkKey.size(), doc.linkKey.size());
        QVERIFY(copy->device("ref:r0") != doc.device("ref:r0"));
        copy->device("ref:r0")->child(u"ENGINE")->setChildText("NAME", "Renamed");
        QCOMPARE(doc.device("ref:r0")->child(u"ENGINE")->textOf(u"NAME"), QString("Router0"));
    }
    void olderFilesImportAsBefore()
    {
        QByteArray xml = documentXml(
            {deviceXml("Router", "ISR9999", "Old", "o", 0, 0, configXml({"interface GigabitEthernet0/0", " ip address 10.0.0.1 255.255.255.0"})),
             hostXml("Pc", "PC-PT", "PC0", "p", "10.0.0.2", "255.255.255.0", "10.0.0.1")},
            {linkXml("eCopper", "eCrossOver", "p", "FastEthernet0", "o", "GigabitEthernet0/0")});
        xml.replace("9.0.1.0858", "7.2.1.0218");
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.packetTracerVersion, QString("7.2.1.0218"));
        QCOMPARE(result.document->majorVersion, 7);
        // As before: an unknown model of a family NetSim simulates becomes one of NetSim's.
        QVERIFY2(result.warnings.join("\n").contains("Old is a ISR9999, which is not in the catalog; imported as"),
                 qPrintable(result.warnings.join("\n")));
        Device *old = named(t, "Old");
        QCOMPARE(old->kind(), DeviceKind::Router);
        QCOMPARE(old->interface("GigabitEthernet0/0")->address, ip("10.0.0.1"));
        QCOMPARE(pings(t, named(t, "PC0"), "10.0.0.1"), 4);
    }
    // A computer is its network card.
    void computersKeepTheirCard()
    {
        const QString gigabitPort = "<PORT><TYPE>eCopperGigabitEthernet</TYPE><IP>10.0.0.5</IP><SUBNET>255.255.255.0</SUBNET>"
                                    "<PORT_GATEWAY></PORT_GATEWAY><PORT_DHCP_ENABLE>false</PORT_DHCP_ENABLE></PORT>";
        const QByteArray xml = documentXml(
            {deviceXml("Pc", "PC-PT", "Fast", "g", 0, 0, moduleTreeXml(slotXml("ePtHostModule", "PT-HOST-NM-1CGE", gigabitPort))),
             deviceXml("Pc", "PC-PT", "Odd", "o", 0, 0,
                       moduleTreeXml(slotXml("ePtHostModule", "PT-HOST-NM-1W-A", portsXml("eHostWirelessA", 1)))),
             deviceXml("Switch", "2960-24TT", "S", "s", 0, 0, {})},
            {linkXml("eCopper", "eStraightThrough", "g", "GigabitEthernet0", "s", "GigabitEthernet0/1")});
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings,
                 QStringList({"Odd is a PC-PT with a PT-HOST-NM-1W-A card, which NetSim keeps but does not simulate yet"}));
        auto *fast = dynamic_cast<Pc *>(named(t, "Fast"));
        QVERIFY(fast);
        QCOMPARE(fast->moduleInSlot(0), QString("PT-HOST-NM-1CGE"));
        QCOMPARE(fast->interfaces().size(), size_t(1));
        QCOMPARE(fast->nic().name, QString("GigabitEthernet0"));
        QCOMPARE(fast->nic().address, ip("10.0.0.5"));
        QCOMPARE(fast->nic().link->type, CableType::CopperStraight);
        QVERIFY(fast->nic().isUp());
        auto *odd = dynamic_cast<PlaceholderDevice *>(named(t, "Odd"));
        QVERIFY(odd);
        QCOMPARE(odd->ptModel, QString("PC-PT"));
        QVERIFY(odd->interfaces().empty()); // its radio has no name NetSim knows
    }
    void wirelessSettingsImport()
    {
        const QByteArray xml = documentXml({accessPointXml("AP", "a", "Lab", "4", "secret123"), laptopXml("Lap", "l", "Lab", "4", "secret123"),
                                            accessPointXml("Open", "o", "Cafe", "0")},
                                           {});
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings, QStringList());
        auto *ap = dynamic_cast<AccessPoint *>(named(t, "AP"));
        QVERIFY(ap);
        QCOMPARE(ap->ssid, QString("Lab"));
        QCOMPARE(ap->wirelessKey, QString("secret123"));
        auto *open = dynamic_cast<AccessPoint *>(named(t, "Open"));
        QCOMPARE(open->ssid, QString("Cafe"));
        QCOMPARE(open->wirelessKey, QString());
        auto *laptop = dynamic_cast<Pc *>(named(t, "Lap"));
        QVERIFY(laptop);
        QCOMPARE(laptop->nic().name, QString("Wireless0"));
        QCOMPARE(laptop->nic().ssid, QString("Lab"));
        QCOMPARE(laptop->nic().wirelessKey, QString("secret123"));
        // Same network and key: the laptop associates by itself.
        QVERIFY(laptop->nic().link);
        const OwnedState owned = result.document->snapshot.value(ap->id());
        QCOMPARE(owned.ssid, QString("Lab"));
        QCOMPARE(owned.wirelessKey, QString("secret123"));
    }
    void unsupportedWirelessSecurityImportsOnlyTheName()
    {
        // WEP (1) and WPA2-Enterprise (5): NetSim cannot represent them.
        const QByteArray xml = documentXml({accessPointXml("Wep", "w", "Old", "1", "1234567890"), accessPointXml("Corp", "c", "Corp", "5", "x")}, {});
        Topology t;
        const PktImport result = importPacketTracerXml(xml, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings.size(), 2);
        QVERIFY2(result.warnings[0].startsWith("Wep: "), qPrintable(result.warnings[0]));
        QVERIFY(result.warnings[0].contains("security"));
        auto *wep = dynamic_cast<AccessPoint *>(named(t, "Wep"));
        QCOMPARE(wep->ssid, QString("Old"));
        QCOMPARE(wep->wirelessKey, QString());
    }
    void switchportLinesThatDoNotApplyAreKept()
    {
        const QStringList l2 = {"interface FastEthernet0/1", " switchport access vlan 5000", " switchport trunk allowed vlan add 30",
                                " switchport mode trunk", "!",
                                "interface FastEthernet0/2", " no switchport", " switchport trunk native vlan 0", "!", "end"};
        const QStringList l3 = {"interface FastEthernet0/1", " no switchport", " switchport access vlan 10", " switchport mode access",
                                " switchport trunk encapsulation dot1q", " ip address 10.0.0.1 255.255.255.0", "!", "end"};
        const QStringList rt = {"interface GigabitEthernet0/0", " switchport mode access", " switchport", "!", "end"};
        Topology t;
        const PktImport result = importPacketTracerXml(
            documentXml({deviceXml("Switch", "2960-24TT", "S", "s", 0, 0, configXml(l2)),
                         deviceXml("MultiLayerSwitch", "3560-24PS", "M", "m", 0, 0, configXml(l3)),
                         deviceXml("Router", "2911", "R", "r", 0, 0, configXml(rt))},
                        {}),
            t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        Interface *s1 = named(t, "S")->interface("FastEthernet0/1");
        QCOMPARE(s1->mode, SwitchportMode::Trunk);
        QCOMPARE(s1->accessVlan, 1);
        QVERIFY(s1->allowedVlans.isEmpty());
        QCOMPARE(s1->extraConfig, QStringList({" switchport access vlan 5000", " switchport trunk allowed vlan add 30"}));
        QCOMPARE(named(t, "S")->interface("FastEthernet0/2")->extraConfig,
                 QStringList({" no switchport", " switchport trunk native vlan 0"}));
        Interface *m1 = named(t, "M")->interface("FastEthernet0/1");
        QVERIFY(!m1->switchport);
        QCOMPARE(m1->address, ip("10.0.0.1"));
        QCOMPARE(m1->extraConfig, QStringList({" switchport access vlan 10", " switchport mode access",
                                                " switchport trunk encapsulation dot1q"}));
        QCOMPARE(named(t, "R")->interface("GigabitEthernet0/0")->extraConfig,
                 QStringList({" switchport mode access", " switchport"}));
    }
    void vlanConfiguration()
    {
        const QStringList sw = {"hostname S", "vlan 30", " name Lab", "interface FastEthernet0/1", " switchport access vlan 10",
                                " switchport mode access", "!", "interface FastEthernet0/2", " switchport access vlan 20", "!",
                                "interface GigabitEthernet0/1", " switchport trunk native vlan 99",
                                " switchport trunk allowed vlan 10,20,30-31", " switchport mode trunk", "!",
                                "interface Vlan1", " no ip address", " shutdown", "!",
                                "interface Vlan10", " ip address 10.0.10.2 255.255.255.0", "!",
                                "ip default-gateway 10.0.10.254", "end"};
        const QStringList rt = {"hostname R", "interface GigabitEthernet0/0", " no ip address", "!",
                                "interface GigabitEthernet0/0.10", " encapsulation dot1Q 10", " ip address 10.0.10.254 255.255.255.0", "!",
                                "interface GigabitEthernet0/0.20", " encapsulation dot1Q 20", " ip address 10.0.20.254 255.255.255.0", "!",
                                "interface GigabitEthernet0/0.99", " encapsulation dot1Q 99 native", " no ip address", "!", "end"};
        const QString vlanDb = "<VLANS><VLAN name=\"default\" number=\"1\"/><VLAN name=\"Sales\" number=\"10\"/>"
                               "<VLAN name=\"Staff\" number=\"20\"/><VLAN name=\"fddi-default\" number=\"1002\"/></VLANS>";
        Topology t;
        const PktImport result = importPacketTracerXml(
            documentXml({deviceXml("Switch", "2960-24TT", "S", "s", 0, 0, configXml(sw) + vlanDb),
                         deviceXml("Router", "2911", "R", "r", 0, 0, configXml(rt)),
                         hostXml("Pc", "PC-PT", "A", "a", "10.0.10.1", "255.255.255.0", "10.0.10.254"),
                         hostXml("Pc", "PC-PT", "B", "b", "10.0.20.1", "255.255.255.0", "10.0.20.254")},
                        {linkXml("eCopper", "eStraightThrough", "a", "FastEthernet0", "s", "FastEthernet0/1"),
                         linkXml("eCopper", "eStraightThrough", "b", "FastEthernet0", "s", "FastEthernet0/2"),
                         linkXml("eCopper", "eStraightThrough", "s", "GigabitEthernet0/1", "r", "GigabitEthernet0/0")}),
            t);
        QVERIFY(result.result.ok);
        QCOMPARE(result.warnings, QStringList());
        auto *s = static_cast<Switch *>(named(t, "S"));
        QCOMPARE(s->vlans().value(10), QString("Sales"));
        QCOMPARE(s->vlans().value(30), QString("Lab"));
        QVERIFY(!s->vlans().contains(1002));
        Interface *trunk = s->interface("GigabitEthernet0/1");
        QCOMPARE(trunk->mode, SwitchportMode::Trunk);
        QCOMPARE(trunk->nativeVlan, 99);
        QCOMPARE(trunk->allowedVlans, QSet<int>({10, 20, 30, 31}));
        // Vlan1 is the switch's own, shut down and without an address as the file says; not kept as text.
        Interface *vlan1 = s->vlanInterfaceFor(1);
        QVERIFY(vlan1);
        QVERIFY(!vlan1->adminUp);
        QVERIFY(!vlan1->hasAddress);
        QVERIFY(!s->extraConfig.join("\n").contains("Vlan"));
        QVERIFY(s->interface("FastEthernet0/1")->modeExplicit); // "switchport mode access" is kept as said
        QVERIFY(!s->interface("FastEthernet0/2")->modeExplicit);
        QVERIFY(trunk->modeExplicit);
        QCOMPARE(s->vlanInterfaceFor(10)->address, ip("10.0.10.2"));
        QCOMPARE(s->staticRoutes()[0].nextHop, ip("10.0.10.254"));
        QVERIFY(named(t, "R")->interface("GigabitEthernet0/0.99")->dot1qNative);
        QVERIFY(t.diagnostics().empty());
        QCOMPARE(pings(t, named(t, "A"), "10.0.20.1"), 4); // inter-VLAN routing over the trunk
        QCOMPARE(pings(t, named(t, "B"), "10.0.10.2"), 4); // and to the switch's management address
    }
    void failedImportLeavesNetworkAlone()
    {
        Topology t;
        addPc(t, "10.0.0.1", 24);
        const PktImport noNetwork = importPacketTracerXml("<PACKETTRACER5><VERSION>9</VERSION></PACKETTRACER5>", t);
        QCOMPARE(noNetwork.result.error, QString("The file does not contain a Packet Tracer network"));
        QVERIFY(!noNetwork.document);
        QVERIFY(!importPacketTracerXml("<PACKETTRACER5><NETWORK><DEVICES>", t).result.ok);
        QVERIFY(!importPacketTracerXml("<html></html>", t).result.ok);
        QVERIFY(!importPacketTracerFile("definitely not a pkt file, just some text....", t).result.ok);
        QCOMPARE(t.devices().size(), size_t(1));
        // An empty network is a valid file.
        QVERIFY(importPacketTracerXml(documentXml({}, {}), t).result.ok);
        QCOMPARE(t.devices().size(), size_t(0));
    }
    void multilayerSwitchConfig()
    {
        const QStringList config = {"ip routing", "interface FastEthernet0/1", " no switchport",
                                    " ip address 10.0.1.1 255.255.255.0", "!", "interface FastEthernet0/2", " shutdown", "!",
                                    "ip route 0.0.0.0 0.0.0.0 10.0.1.254", "end"};
        Topology t;
        const PktImport result = importPacketTracerXml(
            documentXml({deviceXml("MultiLayerSwitch", "3560-24PS", "Core", "c", 5, 6, configXml(config))}, {}), t);
        QVERIFY(result.result.ok);
        QCOMPARE(result.warnings, QStringList());
        auto *mls = dynamic_cast<MultilayerSwitch *>(named(t, "Core"));
        QVERIFY(mls);
        QVERIFY(mls->ipRouting);
        QVERIFY(!mls->interface("FastEthernet0/1")->switchport);
        QCOMPARE(mls->interface("FastEthernet0/1")->address, ip("10.0.1.1"));
        QVERIFY(mls->interface("FastEthernet0/2")->switchport);
        QVERIFY(!mls->interface("FastEthernet0/2")->adminUp);
        QCOMPARE(int(mls->staticRoutes().size()), 1);
    }
    // Optional: point PKT_SAMPLE at a real Packet Tracer file (or its decoded XML) to see how it imports.
    void realFileIfProvided()
    {
        const QByteArray path = qgetenv("PKT_SAMPLE");
        if (path.isEmpty())
            QSKIP("PKT_SAMPLE not set");
        QFile file(QString::fromLocal8Bit(path));
        QVERIFY(file.open(QIODevice::ReadOnly));
        Topology t;
        const QByteArray data = file.readAll();
        // A .pkt, or the XML decoded from one.
        const PktImport result = data.trimmed().startsWith('<') ? importPacketTracerXml(data, t) : importPacketTracerFile(data, t);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        int placeholders = 0, placeholderCables = 0, otherPorts = 0;
        for (const auto &d : t.devices()) {
            placeholders += d->kind() == DeviceKind::Placeholder;
            for (const auto &i : d->interfaces())
                otherPorts += i->media == PortMedia::Other;
        }
        for (const auto &l : t.links())
            placeholderCables += l->type == CableType::Placeholder;
        qInfo() << "Packet Tracer" << result.packetTracerVersion << "devices" << t.devices().size() << "links" << t.links().size()
                << "placeholders" << placeholders << "placeholder cables" << placeholderCables << "other ports" << otherPorts
                << "warnings" << result.warnings.size();
        QCOMPARE(result.document->deviceRef.size(), qsizetype(t.devices().size()));
        QCOMPARE(result.document->linkKey.size(), qsizetype(t.links().size()));
        for (const auto &d : t.devices()) {
            QStringList ports;
            for (const auto &i : d->interfaces()) {
                if (i->hasAddress || i->link)
                    ports << QString("%1 %2%3%4").arg(i->shortName(), i->hasAddress ? i->address.toString() + "/" + QString::number(i->prefix) : "-",
                                                      i->link ? " " + cableTypeName(i->link->type) : "", i->isUp() ? " up" : " DOWN");
            }
            QStringList modules;
            for (const QString &m : d->modules())
                modules << (m.isEmpty() ? "-" : m);
            qInfo().noquote() << " " << d->name << d->model().id << "[" + modules.join(",") + "]"
                              << QString("(%1,%2)").arg(d->x).arg(d->y) << ports.join(" | ");
        }
        for (const QString &w : result.warnings)
            qInfo().noquote() << "  warning:" << w;
        for (const Diagnostic &d : t.diagnostics())
            qInfo().noquote() << "  hint:" << d.message;
    }
};

QTEST_APPLESS_MAIN(TestPkt)
#include "tst_pkt.moc"
