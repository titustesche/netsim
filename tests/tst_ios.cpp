#include "testutil.h"

#include "cli/iossession.h"
#include "core/multilayerswitch.h"
#include "core/pktimport.h"

using namespace sim;
using namespace testutil;

struct Console {
    QString text;
    void attach(TerminalSession &s) { s.onOutput = [this](const QString &t) { text += t; }; }
    QString take()
    {
        QString t = text;
        text.clear();
        return t;
    }
};

class TestIos : public QObject {
    Q_OBJECT
private slots:
    void interfaceNames()
    {
        QCOMPARE(expandInterfaceName("g0/0"), std::optional<QString>("GigabitEthernet0/0"));
        QCOMPARE(expandInterfaceName("gi0/1"), std::optional<QString>("GigabitEthernet0/1"));
        QCOMPARE(expandInterfaceName("GigabitEthernet 0/2"), std::optional<QString>("GigabitEthernet0/2"));
        QCOMPARE(expandInterfaceName("fa0/24"), std::optional<QString>("FastEthernet0/24"));
        QCOMPARE(expandInterfaceName("f0"), std::optional<QString>("FastEthernet0"));
        QCOMPARE(expandInterfaceName("s0/1/0"), std::optional<QString>("Serial0/1/0"));
        QCOMPARE(expandInterfaceName("serial0/0"), std::optional<QString>("Serial0/0"));
        QCOMPARE(expandInterfaceName("gi0/0/2"), std::optional<QString>("GigabitEthernet0/0/2"));
        QVERIFY(!expandInterfaceName("g0/0/0/0"));
        QVERIFY(!expandInterfaceName("tunnel0"));
        QVERIFY(!expandInterfaceName("gig"));
        QVERIFY(!expandInterfaceName("0/0"));
    }
    void configureInterface()
    {
        Topology t;
        Router *r = addRouter(t);
        Pc *pc = addPc(t, "10.0.1.10", 24, "10.0.1.1");
        t.connect(pc->nic(), port(r, 0));
        IosSession s(*r);
        Console c;
        c.attach(s);
        int stateChanges = 0;
        s.onStateChanged = [&] { ++stateChanges; };

        QCOMPARE(s.prompt(), QString("Router1>"));
        s.execute("en");
        QCOMPARE(s.prompt(), QString("Router1#"));
        s.execute("conf t");
        QCOMPARE(s.prompt(), QString("Router1(config)#"));
        QCOMPARE(c.take(), QString("Enter configuration commands, one per line.  End with CNTL/Z.\n"));
        s.execute("int g0/0");
        QCOMPARE(s.prompt(), QString("Router1(config-if)#"));
        s.execute("ip add 10.0.1.1 255.255.255.0");
        QCOMPARE(c.take(), QString());
        s.execute("no sh");
        QCOMPARE(c.take(), QString("%LINK-5-CHANGED: Interface GigabitEthernet0/0, changed state to up\n"
                                   "%LINEPROTO-5-UPDOWN: Line protocol on Interface GigabitEthernet0/0, changed state to up\n"));
        s.execute("no shutdown"); // already up: silent
        QCOMPARE(c.take(), QString());
        s.execute("description LAN to the PCs");
        s.execute("end");
        QCOMPARE(s.prompt(), QString("Router1#"));
        QVERIFY(stateChanges >= 4);

        QVERIFY(port(r, 0).adminUp);
        QCOMPARE(port(r, 0).address, ip("10.0.1.1"));
        QCOMPARE(port(r, 0).prefix, 24);
        QCOMPARE(port(r, 0).description, QString("LAN to the PCs"));

        s.execute("sh ip int br");
        const QStringList lines = c.take().split('\n');
        QCOMPARE(lines[0], QString("Interface              IP-Address      OK? Method Status                Protocol"));
        QCOMPARE(lines[1], QString("GigabitEthernet0/0     10.0.1.1        YES manual up                    up"));
        QCOMPARE(lines[2], QString("GigabitEthernet0/1     unassigned      YES unset  administratively down down"));

        s.execute("conf t");
        s.execute("interface gig 0/0");
        QCOMPARE(s.prompt(), QString("Router1(config-if)#"));
        c.take();
        s.execute("shutdown");
        QCOMPARE(c.take(), QString("%LINK-5-CHANGED: Interface GigabitEthernet0/0, changed state to administratively down\n"
                                   "%LINEPROTO-5-UPDOWN: Line protocol on Interface GigabitEthernet0/0, changed state to down\n"));
        s.execute("no ip address");
        QVERIFY(!port(r, 0).hasAddress);
        s.execute("exit");
        QCOMPARE(s.prompt(), QString("Router1(config)#"));
        s.execute("exit");
        QCOMPARE(s.prompt(), QString("Router1#"));
        s.execute("disable");
        QCOMPARE(s.prompt(), QString("Router1>"));
    }
    void addressErrors()
    {
        Topology t;
        Router *r = addRouter(t);
        IosSession s(*r);
        Console c;
        c.attach(s);
        for (const char *cmd : {"en", "conf t", "int g0/0", "ip address 10.0.1.1 255.255.255.0", "int g0/1"})
            s.execute(cmd);
        c.take();
        s.execute("ip address 10.0.1.129 255.255.255.128");
        QCOMPARE(c.take(), QString("% 10.0.1.128/25 overlaps with GigabitEthernet0/0\n"));
        s.execute("ip address 10.0.2.0 255.255.255.0");
        QCOMPARE(c.take(), QString("Bad mask /24 for address 10.0.2.0\n"));
        s.execute("ip address 10.0.2.1 255.0.255.0");
        QCOMPARE(c.take(), QString("Bad mask 0xFF00FF00 for address 10.0.2.1\n"));
        s.execute("ip address 127.0.0.1 255.0.0.0");
        QCOMPARE(c.take(), QString("Not a valid host address - 127.0.0.1\n"));
        s.execute("ip address 10.0.2.300 255.255.255.0");
        QVERIFY(c.take().contains("% Invalid input detected at '^' marker."));
        QVERIFY(!port(r, 1).hasAddress);
        s.execute("int g0/9");
        QCOMPARE(c.take(), QString("%Invalid interface type and number\n"));
        s.execute("int serial0/0"); // valid name, but this router has no such port
        QCOMPARE(c.take(), QString("%Invalid interface type and number\n"));
        s.execute("int tunnel0");
        QVERIFY(c.take().contains("% Invalid input"));
    }
    void staticRoutes()
    {
        ThreeRouterLab l;
        IosSession s(*l.r1);
        Console c;
        c.attach(s);
        s.execute("en");
        s.execute("conf t");
        c.take();
        s.execute("ip route 172.16.0.0 255.255.0.0 10.0.2.2");
        QCOMPARE(int(l.r1->staticRoutes().size()), 3);
        s.execute("ip route 172.16.5.0 255.255.0.0 10.0.2.2");
        QCOMPARE(c.take(), QString("%Inconsistent address and mask\n"));
        s.execute("ip route 0.0.0.0 0.0.0.0 10.0.2.2");
        QCOMPARE(int(l.r1->staticRoutes().size()), 4);
        s.execute("ip route 9.0.0.0 255.0.0.0 10.0.2.1");
        QCOMPARE(c.take(), QString("%Invalid next hop address (it's this router)\n"));
        s.execute("no ip route 172.16.0.0 255.255.0.0 10.0.2.2");
        QCOMPARE(int(l.r1->staticRoutes().size()), 3);
        s.execute("no ip route 172.16.0.0 255.255.0.0 10.0.2.2");
        QCOMPARE(c.take(), QString("%No matching route to delete\n"));

        s.execute("do sh ip route");
        QCOMPARE(c.take(), QString("Codes: C - connected, S - static, * - candidate default\n\n"
                                   "Gateway of last resort is 10.0.2.2 to network 0.0.0.0\n\n"
                                   "S*   0.0.0.0/0 [1/0] via 10.0.2.2\n"
                                   "C    10.0.1.0/24 is directly connected, GigabitEthernet0/0\n"
                                   "C    10.0.2.0/24 is directly connected, GigabitEthernet0/1\n"
                                   "S    10.0.3.0/24 [1/0] via 10.0.2.2\n"
                                   "S    10.0.4.0/24 [1/0] via 10.0.2.2\n"));
        QCOMPARE(s.prompt(), QString("Router1(config)#"));
        s.execute("do show ip rxute");
        QCOMPARE(c.take().split('\n')[0], QString(16 + 3 + 8, ' ') + "^");
    }
    void errors()
    {
        Topology t;
        Router *r = addRouter(t);
        IosSession s(*r);
        Console c;
        c.attach(s);
        s.execute("e");
        QCOMPARE(c.take(), QString("% Ambiguous command:  \"e\"\n"));
        s.execute("configure terminal"); // not available in user EXEC
        QCOMPARE(c.take(), QString(QString(8, ' ') + "^\n% Invalid input detected at '^' marker.\n\n"));
        s.execute("en");
        s.execute("c");
        QCOMPARE(c.take(), QString("% Ambiguous command:  \"c\"\n"));
        s.execute("show ip rxute");
        QCOMPARE(c.take(), QString(QString(8 + 8, ' ') + "^\n% Invalid input detected at '^' marker.\n\n"));
        s.execute("show ip");
        QCOMPARE(c.take(), QString("% Incomplete command.\n"));
        s.execute("show ip route extra");
        QCOMPARE(c.take().split('\n')[0], QString(8 + 14, ' ') + "^");
        s.execute("   ");
        QCOMPARE(c.take(), QString());
        s.execute("show running-config");
        QVERIFY(c.take().contains("hostname Router1"));
        s.execute("disable");
        s.execute("show running-config");
        QVERIFY(c.take().contains("% Invalid input"));
    }
    void helpAndCompletion()
    {
        Topology t;
        Router *r = addRouter(t);
        IosSession s(*r);
        Console c;
        c.attach(s);
        s.execute("en");
        s.execute("conf t");
        c.take();
        s.execute("?");
        const QString help = c.take();
        QVERIFY2(help.contains("  hostname         Set system's network name\n"), qPrintable(help));
        QVERIFY(help.contains("  interface        Select an interface to configure\n"));
        QVERIFY(help.contains("  ip               IP information and configuration\n"));
        QVERIFY(help.contains("  no "));
        s.execute("i?");
        QCOMPARE(c.take(), QString("  interface        Select an interface to configure\n"
                                   "  ip               IP information and configuration\n"));
        s.execute("ip route ?");
        QCOMPARE(c.take(), QString("  A.B.C.D          Establish a static route\n"));
        s.execute("end");
        s.execute("show ip route ?");
        QCOMPARE(c.take(), QString("  <cr>\n"));
        s.execute("bogus ?");
        QCOMPARE(c.take(), QString("% Unrecognized command\n"));

        QCOMPARE(s.complete("conf"), QString("configure "));
        QCOMPARE(s.complete("configure t"), QString("configure terminal "));
        QCOMPARE(s.complete("c"), QString("c"));
        QCOMPARE(s.complete("sh ip ro"), QString("sh ip route "));
        QCOMPARE(s.complete("show "), QString("show "));
        QCOMPARE(s.complete("zzz"), QString("zzz"));
    }
    void hostname()
    {
        Topology t;
        Router *r = addRouter(t);
        int changes = 0;
        t.onChanged = [&] { ++changes; };
        IosSession s(*r);
        Console c;
        c.attach(s);
        s.execute("en");
        s.execute("conf t");
        s.execute("hostname R1");
        QCOMPARE(s.prompt(), QString("R1(config)#"));
        QCOMPARE(r->hostname, QString("R1"));
        QCOMPARE(r->name, QString("Router1")); // the canvas label is not the hostname
        QCOMPARE(changes, 1);
        s.execute("end");
        c.take();
        s.execute("show running-config");
        QVERIFY(c.take().contains("hostname R1\n"));
        s.execute("conf t");
        s.execute("hostname 9lives");
        QVERIFY(c.take().contains("% Invalid hostname\n"));
        // Global command from interface mode drops back to global configuration.
        s.execute("int g0/0");
        s.execute("hostname Edge");
        QCOMPARE(s.prompt(), QString("Edge(config)#"));
    }
    void displayNameDoesNotChangeThePrompt()
    {
        Topology t;
        Router *r = addRouter(t);
        IosSession s(*r);
        r->name = "ISP ROUTER";
        QCOMPARE(s.prompt(), QString("Router1>"));
    }
    void pingAndTraceroute()
    {
        ThreeRouterLab l;
        IosSession s(*l.r1);
        Console c;
        c.attach(s);
        s.execute("ping 10.0.4.10");
        QVERIFY(s.busy());
        s.execute("enable"); // ignored while busy
        QVERIFY(l.t.sim().runUntilIdle());
        QVERIFY(!s.busy());
        QCOMPARE(s.prompt(), QString("Router1>"));
        QString out = c.take();
        QVERIFY2(out.contains("Sending 5, 100-byte ICMP Echos to 10.0.4.10, timeout is 2 seconds:\n!!!!!\n"
                              "Success rate is 100 percent (5/5), round-trip min/avg/max = 6/"), qPrintable(out));

        s.execute("ping 172.16.0.1");
        QVERIFY(l.t.sim().runUntilIdle());
        out = c.take();
        QVERIFY2(out.contains(".....\nSuccess rate is 0 percent (0/5)\n"), qPrintable(out));

        s.execute("traceroute 10.0.4.10");
        QVERIFY(l.t.sim().runUntilIdle());
        out = c.take();
        QVERIFY2(out.contains("Tracing the route to 10.0.4.10\n\n"
                              "  1   10.0.2.2   2 msec  2 msec  2 msec\n"
                              "  2   10.0.3.2   4 msec  4 msec  4 msec\n"
                              "  3   10.0.4.10   6 msec  6 msec  6 msec\n"), qPrintable(out));

        s.execute("ping 10.0.2.99");
        l.t.sim().runUntil(l.t.sim().now() + 3 * kSec);
        s.interrupt();
        QVERIFY(!s.busy());
        QVERIFY(c.take().contains("Success rate is 0 percent (0/1)"));
    }
    void showTables()
    {
        ThreeRouterLab l;
        IosSession s(*l.r1);
        Console c;
        c.attach(s);
        s.execute("en");
        s.execute("ping 10.0.1.10");
        l.t.sim().runUntilIdle();
        c.take();
        s.execute("show arp");
        const QString arp = c.take();
        QVERIFY2(arp.contains(QString("Internet  10.0.1.1                 -  %1  ARPA   GigabitEthernet0/0\n")
                                  .arg(port(l.r1, 0).mac.toCiscoString())), qPrintable(arp));
        QVERIFY(arp.contains(QString("Internet  10.0.1.10                0  %1  ARPA   GigabitEthernet0/0\n")
                                 .arg(l.pc1->nic().mac.toCiscoString())));
        s.execute("clear arp-cache");
        QVERIFY(l.r1->ip().arpTable().empty());

        s.execute("show run");
        const QString run = c.take();
        QVERIFY2(run.contains("interface GigabitEthernet0/0\n ip address 10.0.1.1 255.255.255.0\n!\n"), qPrintable(run));
        QVERIFY(run.contains("interface GigabitEthernet0/2\n no ip address\n shutdown\n!\n"));
        QVERIFY(run.contains("ip route 10.0.3.0 255.255.255.0 10.0.2.2\n"));
        QVERIFY(run.endsWith("!\nend\n"));
        s.execute("show interfaces");
        QVERIFY(c.take().contains("GigabitEthernet0/0 is up, line protocol is up\n"));
    }
    void switchConsole()
    {
        Topology t;
        Pc *a = addPc(t, "10.0.0.1", 24);
        Pc *b = addPc(t, "10.0.0.2", 24);
        Switch *sw = addSwitch(t);
        cable(t, a, sw);
        cable(t, b, sw);
        PingProcess ping(ipHostOf(*a), ip("10.0.0.2"), 1);
        ping.start();
        t.sim().runUntilIdle();

        IosSession s(*sw);
        Console c;
        c.attach(s);
        QCOMPARE(s.prompt(), QString("Switch1>"));
        s.execute("en");
        s.execute("show mac address-table");
        const QString table = c.take();
        QVERIFY2(table.contains(QString("   1    %1    DYNAMIC     Fa0/1\n").arg(a->nic().mac.toCiscoString())), qPrintable(table));
        QVERIFY(table.contains(QString("   1    %1    DYNAMIC     Fa0/2\n").arg(b->nic().mac.toCiscoString())));
        s.execute("clear mac address-table");
        QVERIFY(sw->macTable().empty());
        s.execute("ping 10.0.0.1"); // no management address yet: nothing can be sent
        QVERIFY(t.sim().runUntilIdle());
        QVERIFY(c.take().contains("Success rate is 0 percent (0/5)"));
        QVERIFY(!s.busy());
        s.execute("show ip route");
        QVERIFY(c.take().contains("% Invalid input"));
        s.execute("conf t");
        s.execute("int fa0/1");
        QCOMPARE(s.prompt(), QString("Switch1(config-if)#"));
        c.take();
        s.execute("ip address 10.0.0.5 255.255.255.0");
        QCOMPARE(c.take(), QString("% IP addresses may not be configured on L2 links\n"));
        s.execute("no switchport"); // layer 2 switch: no routed ports, only "no switchport access vlan"
        QCOMPARE(c.take(), QString("% Incomplete command.\n"));
        QVERIFY(port(sw, 0).switchport);
        s.execute("shutdown");
        QVERIFY(!port(sw, 0).adminUp);
        QVERIFY(!a->nic().isUp());
        s.execute("do show run");
        QVERIFY(c.take().contains("interface FastEthernet0/1\n shutdown\n!\n"));
    }
    void serialInterface()
    {
        Topology t;
        Router *r = static_cast<Router *>(t.addDevice(*findModel("2911")));
        QVERIFY(t.setModule(*r, 0, "HWIC-2T").ok);
        IosSession s(*r);
        Console c;
        c.attach(s);
        for (const char *cmd : {"en", "conf t", "int s0/0/0", "ip address 10.1.1.1 255.255.255.252", "clock rate 64000", "no shut"})
            s.execute(cmd);
        QCOMPARE(s.prompt(), QString("Router1(config-if)#"));
        Interface *serial = r->interface("Serial0/0/0");
        QCOMPARE(serial->address, ip("10.1.1.1"));
        QCOMPARE(serial->clockRate, quint32(64000));
        QVERIFY(serial->adminUp);
        c.take();
        s.execute("clock rate banana");
        QCOMPARE(c.take(), QString("%Error: Unknown clock rate\n"));
        s.execute("int g0/0");
        s.execute("clock rate 64000");
        QCOMPARE(c.take(), QString("%Error: This command applies only to serial interfaces\n"));
        s.execute("do show run");
        const QString run = c.take();
        QVERIFY2(run.contains("interface Serial0/0/0\n ip address 10.1.1.1 255.255.255.252\n clock rate 64000\n!\n"), qPrintable(run));
        s.execute("do sh ip int br");
        QVERIFY(c.take().contains("Serial0/0/0            10.1.1.1        YES manual down                  down"));
    }
    void multilayerSwitchConsole()
    {
        Topology t;
        auto *mls = static_cast<MultilayerSwitch *>(t.addDevice(*findModel("3560-24PS")));
        IosSession s(*mls);
        Console c;
        c.attach(s);
        QCOMPARE(s.prompt(), QString("MLSwitch1>"));
        for (const char *cmd : {"en", "conf t", "int fa0/1"})
            s.execute(cmd);
        c.take();
        s.execute("ip address 10.0.1.1 255.255.255.0");
        QCOMPARE(c.take(), QString("% IP addresses may not be configured on L2 links\n"));
        s.execute("no switchport");
        s.execute("ip address 10.0.1.1 255.255.255.0");
        QCOMPARE(c.take(), QString());
        QVERIFY(!port(mls, 0).switchport);
        QCOMPARE(port(mls, 0).address, ip("10.0.1.1"));
        s.execute("exit");
        s.execute("ip routing");
        QVERIFY(mls->ipRouting);
        s.execute("ip route 0.0.0.0 0.0.0.0 10.0.1.254");
        QCOMPARE(int(mls->staticRoutes().size()), 1);
        s.execute("do show run");
        const QString run = c.take();
        QVERIFY2(run.contains("hostname MLSwitch1\n!\nip routing\n!\n"), qPrintable(run));
        QVERIFY(run.contains("interface FastEthernet0/1\n no switchport\n ip address 10.0.1.1 255.255.255.0\n!\n"));
        QVERIFY(run.contains("interface FastEthernet0/2\n!\n"));
        s.execute("do show mac address-table");
        QVERIFY(c.take().contains("Mac Address Table"));
        s.execute("do show ip route");
        QVERIFY(c.take().contains("Gateway of last resort"));
        s.execute("no ip routing");
        QVERIFY(!mls->ipRouting);
        s.execute("int fa0/1");
        s.execute("switchport");
        QVERIFY(port(mls, 0).switchport);
        QVERIFY(!port(mls, 0).hasAddress);
        // A plain router has no switchport command.
        Router *r = addRouter(t);
        IosSession rs(*r);
        Console rc;
        rc.attach(rs);
        for (const char *cmd : {"en", "conf t", "int g0/0", "switchport"})
            rs.execute(cmd);
        QVERIFY(rc.take().contains("% Invalid input"));
    }
    // An imported switch shows its configuration as the file had it, with NetSim's own Vlan1.
    void importedSwitchShowsItsSwitchportLines()
    {
        QString xml = "<PACKETTRACER5><VERSION>9.0.1.0858</VERSION><NETWORK><DEVICES><DEVICE><ENGINE>"
                      "<TYPE model=\"3560-24PS\">MultiLayerSwitch</TYPE><NAME>Core</NAME><SAVE_REF_ID>c</SAVE_REF_ID><RUNNINGCONFIG>";
        for (const char *line : {"hostname Core", "interface FastEthernet0/1", " switchport trunk encapsulation dot1q",
                                 " switchport mode trunk", "!", "interface FastEthernet0/2", " switchport access vlan 10",
                                 " switchport mode access", "!", "interface FastEthernet0/3", "!", "interface Vlan1",
                                 " no ip address", " shutdown", "!", "end"})
            xml += QString("<LINE>%1</LINE>").arg(line);
        xml += "</RUNNINGCONFIG></ENGINE></DEVICE></DEVICES><LINKS/></NETWORK></PACKETTRACER5>";
        Topology t;
        const PktImport imported = importPacketTracerXml(xml.toUtf8(), t);
        QVERIFY2(imported.result.ok, qPrintable(imported.result.error));
        auto *core = static_cast<MultilayerSwitch *>(t.devices()[0].get());
        IosSession s(*core);
        Console c;
        c.attach(s);
        s.execute("en");
        c.take();
        s.execute("show running-config");
        QString run = c.take();
        QVERIFY2(run.contains("interface FastEthernet0/1\n switchport trunk encapsulation dot1q\n switchport mode trunk\n!\n"),
                 qPrintable(run));
        QVERIFY(run.contains("interface FastEthernet0/2\n switchport access vlan 10\n switchport mode access\n!\n"));
        QVERIFY(run.contains("interface FastEthernet0/3\n!\n"));
        QVERIFY(run.contains("interface Vlan1\n no ip address\n shutdown\n!\n"));
        QCOMPARE(run.count("interface Vlan1"), 1);
        // Configured in NetSim: still one Vlan1 block.
        for (const char *cmd : {"conf t", "int vlan 1", "ip address 10.0.0.2 255.255.255.0", "no shutdown", "exit",
                                "int fa0/4", "switchport mode access", "int fa0/5", "switchport trunk encapsulation dot1q", "end"})
            s.execute(cmd);
        c.take();
        s.execute("show running-config");
        run = c.take();
        QCOMPARE(run.count("interface Vlan1"), 1);
        QVERIFY2(run.contains("interface Vlan1\n ip address 10.0.0.2 255.255.255.0\n!\n"), qPrintable(run));
        QVERIFY(run.contains("interface FastEthernet0/4\n switchport mode access\n!\n"));
        QVERIFY(run.contains("interface FastEthernet0/5\n switchport trunk encapsulation dot1q\n!\n"));
    }
    void runningConfigKeepsUnknownLines()
    {
        Topology t;
        Router *r = addRouter(t);
        configure(r, 0, "10.0.0.1", 24);
        r->addStaticRoute(Ipv4Network(ip("10.9.0.0"), 16), ip("10.0.0.2"));
        r->extraConfig = {"ip nat inside source list 1 interface GigabitEthernet0/1 overload",
                          "access-list 1 permit 10.0.0.0 0.0.0.255"};
        port(r, 0).extraConfig = {" ip nat inside"};
        r->addOtherPort("Console", "eConsole"); // not an IOS interface
        IosSession s(*r);
        Console c;
        c.attach(s);
        s.execute("en");
        c.take();
        s.execute("show running-config");
        const QString text = c.take();
        QVERIFY2(text.contains("interface GigabitEthernet0/0\n ip address 10.0.0.1 255.255.255.0\n ip nat inside\n!\n"),
                 qPrintable(text));
        QVERIFY2(text.endsWith("ip route 10.9.0.0 255.255.0.0 10.0.0.2\n!\n"
                               "ip nat inside source list 1 interface GigabitEthernet0/1 overload\n"
                               "access-list 1 permit 10.0.0.0 0.0.0.255\n!\nend\n"),
                 qPrintable(text));
        QVERIFY(!text.contains("Console"));
        s.execute("show ip interface brief");
        QVERIFY(!c.take().contains("Console"));
        // Nothing can be configured on such a port, not even a subinterface (a port of a module
        // NetSim does not simulate has an IOS name).
        r->addOtherPort("FastEthernet0/1/0", "eCopperFastEthernet");
        const size_t ports = r->interfaces().size();
        s.execute("conf t");
        c.take();
        for (const char *cmd : {"interface fa0/1/0", "interface fa0/1/0.10"}) {
            s.execute(cmd);
            const QString refused = c.take();
            QVERIFY2(refused.startsWith("% FastEthernet0/1/0 is not simulated yet\n"), qPrintable(refused));
            QCOMPARE(s.prompt(), QString("Router1(config)#"));
        }
        QCOMPARE(r->interfaces().size(), ports);
        QVERIFY(!r->interface("FastEthernet0/1/0.10"));
        QVERIFY(!r->addSubinterface(*r->interface("Console"), 1).ok);
    }
};

QTEST_APPLESS_MAIN(TestIos)
#include "tst_ios.moc"
