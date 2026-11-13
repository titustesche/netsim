#include "testutil.h"

#include "cli/pcshell.h"

using namespace sim;
using namespace testutil;

struct Console {
    QString text;
    int clears = 0;
    void attach(TerminalSession &s)
    {
        s.onOutput = [this](const QString &t) { text += t; };
        s.onClear = [this] { ++clears; };
    }
    QString take()
    {
        QString t = text;
        text.clear();
        return t;
    }
};

class TestPcShell : public QObject {
    Q_OBJECT
private slots:
    void pingSuccess()
    {
        ThreeRouterLab l;
        PcShell shell(*l.pc1);
        Console c;
        c.attach(shell);
        QCOMPARE(shell.prompt(), QString("C:\\>"));
        shell.execute("ping 10.0.4.10");
        QVERIFY(shell.busy());
        shell.execute("ipconfig"); // ignored while busy
        QVERIFY(l.t.sim().runUntilIdle());
        QVERIFY(!shell.busy());
        const QString out = c.take();
        QVERIFY2(out.startsWith("\nPinging 10.0.4.10 with 32 bytes of data:\n\n"), qPrintable(out));
        QCOMPARE(out.count("Reply from 10.0.4.10: bytes=32 time=8ms TTL=125\n"), 3);
        QVERIFY(out.contains("Reply from 10.0.4.10: bytes=32 time=16ms TTL=125\n")); // first: ARP on every hop
        QVERIFY(out.contains("Ping statistics for 10.0.4.10:\n    Packets: Sent = 4, Received = 4, Lost = 0 (0% loss),\n"));
        QVERIFY(out.contains("    Minimum = 8ms, Maximum = 16ms, Average = 10ms\n"));
        QVERIFY(!out.contains("Physical Address"));
    }
    void pingFailures()
    {
        ThreeRouterLab l;
        PcShell shell(*l.pc1);
        Console c;
        c.attach(shell);
        shell.execute("ping 10.0.1.99");
        QVERIFY(l.t.sim().runUntilIdle());
        QString out = c.take();
        QCOMPARE(out.count("Request timed out.\n"), 4);
        QVERIFY(out.contains("Sent = 4, Received = 0, Lost = 4 (100% loss),"));
        QVERIFY(!out.contains("Approximate"));

        shell.execute("ping 172.16.0.1");
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(c.take().count("Reply from 10.0.1.1: Destination host unreachable.\n"), 4);

        shell.execute("ping nonsense");
        QCOMPARE(c.take(), QString("Ping request could not find host nonsense. Please check the name and try again.\n"));
        QVERIFY(!shell.busy());
        shell.execute("ping");
        QCOMPARE(c.take(), QString("Usage: ping target_address\n"));
    }
    void fastReply()
    {
        Topology t;
        Pc *a = addPc(t, "10.0.0.1", 24);
        PcShell shell(*a);
        Console c;
        c.attach(shell);
        shell.execute("PING 10.0.0.1");
        QVERIFY(t.sim().runUntilIdle());
        QCOMPARE(c.take().count("Reply from 10.0.0.1: bytes=32 time<1ms TTL=128\n"), 4);
    }
    void tracert()
    {
        ThreeRouterLab l;
        PcShell shell(*l.pc1);
        Console c;
        c.attach(shell);
        shell.execute("tracert 10.0.4.10");
        QVERIFY(shell.busy());
        QVERIFY(l.t.sim().runUntilIdle());
        const QStringList lines = c.take().split('\n');
        QCOMPARE(lines[1], QString("Tracing route to 10.0.4.10 over a maximum of 30 hops:"));
        QCOMPARE(lines[3], QString("  1    4 ms     2 ms     2 ms   10.0.1.1"));
        QVERIFY2(lines[4].startsWith("  2") && lines[4].endsWith("  10.0.2.2"), qPrintable(lines[4]));
        QVERIFY(lines[5].endsWith("  10.0.3.2"));
        QVERIFY(lines[6].endsWith("  10.0.4.10"));
        QCOMPARE(lines[8], QString("Trace complete."));
        QVERIFY(!shell.busy());
    }
    void tracertTimeoutsAndInterrupt()
    {
        ThreeRouterLab l;
        PcShell shell(*l.pc1);
        Console c;
        c.attach(shell);
        shell.execute("tracert 10.0.4.99");
        l.t.sim().runUntil(20 * kSec);
        QVERIFY(shell.busy());
        shell.interrupt();
        QVERIFY(!shell.busy());
        const QString out = c.take();
        QVERIFY2(out.contains("  4     *        *        *     Request timed out.\n"), qPrintable(out));
        QVERIFY(out.endsWith("Control-C\n^C\n"));
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(c.take(), QString());
    }
    void interruptPing()
    {
        ThreeRouterLab l;
        PcShell shell(*l.pc1);
        Console c;
        c.attach(shell);
        shell.execute("ping 10.0.1.99");
        l.t.sim().runUntil(3 * kSec);
        shell.interrupt();
        QVERIFY(!shell.busy());
        const QString out = c.take();
        QVERIFY(out.contains("Control-C\n"));
        QVERIFY(out.contains("Sent = 1, Received = 0, Lost = 1 (100% loss),"));
        shell.interrupt(); // nothing running: no output
        QCOMPARE(c.take(), QString());
    }
    void ipconfigAndArp()
    {
        ThreeRouterLab l;
        PcShell shell(*l.pc1);
        Console c;
        c.attach(shell);
        shell.execute("ipconfig");
        const QString out = c.take();
        QVERIFY(out.contains("IPv4 Address. . . . . . . . . . : 10.0.1.10\n"));
        QVERIFY(out.contains("Subnet Mask . . . . . . . . . . : 255.255.255.0\n"));
        QVERIFY(out.contains("Default Gateway . . . . . . . . : 10.0.1.1\n"));
        shell.execute("arp -a");
        QCOMPARE(c.take(), QString("No ARP Entries Found.\n"));
        shell.execute("ping 10.0.1.1");
        l.t.sim().runUntilIdle();
        c.take();
        shell.execute("arp -a");
        QVERIFY(c.take().contains(QString("  10.0.1.1              %1").arg(port(l.r1, 0).mac.toString().toLower().replace(':', '-'))));
    }
    void misc()
    {
        Topology t;
        Pc *a = addPc(t, nullptr, 0);
        PcShell shell(*a);
        Console c;
        c.attach(shell);
        shell.execute("   ");
        QCOMPARE(c.take(), QString());
        shell.execute("format c:");
        QCOMPARE(c.take(), QString("'format' is not recognized as an internal or external command.\n"));
        shell.execute("cls");
        QCOMPARE(c.clears, 1);
        shell.execute("help");
        QVERIFY(c.take().contains("tracert"));
        shell.execute("ipconfig");
        QVERIFY(c.take().contains("IPv4 Address. . . . . . . . . . : \n"));
        shell.execute("ping 10.0.0.2"); // no address configured
        QVERIFY(t.sim().runUntilIdle());
        QCOMPARE(c.take().count("Request timed out.\n"), 4);
    }
};

QTEST_APPLESS_MAIN(TestPcShell)
#include "tst_pcshell.moc"
