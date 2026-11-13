#include "core/addresses.h"

#include <QtTest>

using namespace sim;

static Ipv4Address ip(const char *s) { return *Ipv4Address::parse(QString::fromLatin1(s)); }

class TestAddresses : public QObject {
    Q_OBJECT
private slots:
    void parseValid()
    {
        auto a = Ipv4Address::parse("192.168.1.10");
        QVERIFY(a);
        QCOMPARE(a->toString(), QString("192.168.1.10"));
        QCOMPARE(a->value(), 0xC0A8010Au);
        QVERIFY(Ipv4Address::parse(" 10.0.0.1 "));
        QCOMPARE(Ipv4Address::parse(" 10.0.0.1 ")->toString(), QString("10.0.0.1"));
        QVERIFY(Ipv4Address::parse("0.0.0.0"));
        QVERIFY(Ipv4Address::parse("255.255.255.255"));
    }
    void parseInvalid_data()
    {
        QTest::addColumn<QString>("text");
        for (const char *s : {"1.2.3", "256.1.1.1", "1.2.3.4.5", "", "a.b.c.d", "1..2.3", "-1.2.3.4",
                              "1.2.3.4/24", "1.2.3.", "+1.2.3.4", "1.2.3.4 5", "1111.1.1.1"})
            QTest::newRow(s) << QString(s);
    }
    void parseInvalid()
    {
        QFETCH(QString, text);
        QVERIFY(!Ipv4Address::parse(text));
    }
    void networkMath()
    {
        Ipv4Network n(ip("192.168.1.77"), 26);
        QCOMPARE(n.address(), ip("192.168.1.64"));
        QCOMPARE(n.broadcast(), ip("192.168.1.127"));
        QCOMPARE(n.firstHost(), ip("192.168.1.65"));
        QCOMPARE(n.lastHost(), ip("192.168.1.126"));
        QCOMPARE(n.hostCount(), quint64(62));
        QCOMPARE(n.mask(), ip("255.255.255.192"));
        QCOMPARE(n.wildcard(), ip("0.0.0.63"));
        QCOMPARE(n.toString(), QString("192.168.1.64/26"));
    }
    void edgePrefixes()
    {
        QCOMPARE(Ipv4Network(ip("10.0.0.5"), 30).hostCount(), quint64(2));
        Ipv4Network p2p(ip("10.0.0.1"), 31);
        QCOMPARE(p2p.hostCount(), quint64(2));
        QVERIFY(p2p.contains(ip("10.0.0.0")));
        QVERIFY(p2p.contains(ip("10.0.0.1")));
        QVERIFY(!p2p.contains(ip("10.0.0.2")));
        QCOMPARE(p2p.firstHost(), ip("10.0.0.0"));
        QCOMPARE(p2p.lastHost(), ip("10.0.0.1"));
        Ipv4Network host(ip("10.0.0.7"), 32);
        QCOMPARE(host.hostCount(), quint64(1));
        QCOMPARE(host.address(), ip("10.0.0.7"));
        Ipv4Network all(ip("10.0.0.7"), 0);
        QCOMPARE(all.address(), ip("0.0.0.0"));
        QVERIFY(all.contains(ip("8.8.8.8")));
        QVERIFY(all.contains(ip("255.255.255.255")));
        QCOMPARE(all.mask(), ip("0.0.0.0"));
    }
    void masks()
    {
        QCOMPARE(Ipv4Network::prefixFromMask(ip("255.255.255.0")), std::optional<int>(24));
        QCOMPARE(Ipv4Network::prefixFromMask(ip("0.0.0.0")), std::optional<int>(0));
        QCOMPARE(Ipv4Network::prefixFromMask(ip("255.255.255.255")), std::optional<int>(32));
        QCOMPARE(Ipv4Network::prefixFromMask(ip("255.255.255.252")), std::optional<int>(30));
        QVERIFY(!Ipv4Network::prefixFromMask(ip("255.0.255.0")));
        QVERIFY(!Ipv4Network::prefixFromMask(ip("0.0.0.255")));
        QCOMPARE(Ipv4Network::parsePrefixOrMask("/24"), std::optional<int>(24));
        QCOMPARE(Ipv4Network::parsePrefixOrMask("24"), std::optional<int>(24));
        QCOMPARE(Ipv4Network::parsePrefixOrMask(" 255.255.255.0 "), std::optional<int>(24));
        QCOMPARE(Ipv4Network::parsePrefixOrMask("/0"), std::optional<int>(0));
        QCOMPARE(Ipv4Network::parsePrefixOrMask("/32"), std::optional<int>(32));
        QVERIFY(!Ipv4Network::parsePrefixOrMask("/33"));
        QVERIFY(!Ipv4Network::parsePrefixOrMask("abc"));
        QVERIFY(!Ipv4Network::parsePrefixOrMask("255.0.255.0"));
        QVERIFY(!Ipv4Network::parsePrefixOrMask(""));
        QVERIFY(!Ipv4Network::parsePrefixOrMask("/-1"));
    }
    void overlaps()
    {
        Ipv4Network a(ip("10.0.0.0"), 24);
        QVERIFY(a.overlaps(Ipv4Network(ip("10.0.0.128"), 25)));
        QVERIFY(Ipv4Network(ip("10.0.0.128"), 25).overlaps(a));
        QVERIFY(!a.overlaps(Ipv4Network(ip("10.0.1.0"), 24)));
        QVERIFY(a.overlaps(Ipv4Network(ip("0.0.0.0"), 0)));
    }
    void hostValidation()
    {
        QVERIFY(!validateHostAddress(ip("192.168.1.0"), 24).ok);
        QCOMPARE(validateHostAddress(ip("192.168.1.0"), 24).error,
                 QString("Address is the network address of 192.168.1.0/24"));
        QCOMPARE(validateHostAddress(ip("192.168.1.255"), 24).error,
                 QString("Address is the broadcast address of 192.168.1.0/24"));
        QVERIFY(validateHostAddress(ip("192.168.1.1"), 24).ok);
        QCOMPARE(validateHostAddress(ip("127.0.0.1"), 8).error,
                 QString("Not a valid host address: reserved range"));
        QVERIFY(!validateHostAddress(ip("224.0.0.5"), 24).ok);
        QVERIFY(!validateHostAddress(ip("0.1.2.3"), 24).ok);
        QVERIFY(validateHostAddress(ip("10.0.0.0"), 31).ok);
        QVERIFY(validateHostAddress(ip("10.0.0.9"), 32).ok);
        QCOMPARE(validateHostAddress(ip("10.0.0.9"), 0).error,
                 QString("Prefix length must be between 1 and 32"));
    }
    void mac()
    {
        MacAddress m(0x00D0BA000001ULL);
        QCOMPARE(m.toString(), QString("00:D0:BA:00:00:01"));
        QCOMPARE(m.toCiscoString(), QString("00d0.ba00.0001"));
        QVERIFY(MacAddress::broadcast().isBroadcast());
        QVERIFY(!m.isBroadcast());
    }
};

QTEST_APPLESS_MAIN(TestAddresses)
#include "tst_addresses.moc"
