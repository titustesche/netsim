#include "core/pktcheck.h"
#include "core/pktfile.h"
#include "core/ptxml.h"

#include <QDir>

#include <QtTest>

using namespace sim;

namespace {
std::unique_ptr<ptxml::Element> parseDoc(const QByteArray &xml)
{
    QString error;
    auto root = ptxml::parse(xml, &error);
    if (!root)
        qFatal("test document does not parse: %s", qPrintable(error));
    return root;
}

QByteArray deviceDoc(const QString &text)
{
    return "<PACKETTRACER5><NETWORK><DEVICES><DEVICE><NAME>R</NAME><NOTE>" + text.toHtmlEscaped().toUtf8()
        + "</NOTE></DEVICE></DEVICES></NETWORK></PACKETTRACER5>";
}

// ---- a small consistent document: a rack holding an 1841 R1, cabled to a PC0 ----
const char *kPath = "{city},{home},{office},{closet},{rack}";

QString portXml(const QString &type)
{
    return QString("<PORT><TYPE>%1</TYPE><POWER>true</POWER></PORT>").arg(type);
}
QString nodeXml(const QString &name, const QString &uuid, int type, const QString &children = {})
{
    return QString("<NODE><TYPE>%3</TYPE><NAME translate=\"true\">%1</NAME><CHILDREN>%4</CHILDREN><UUID_STR>%2</UUID_STR></NODE>")
        .arg(name, uuid)
        .arg(type)
        .arg(children);
}
QString deviceXml(const QString &model, const QString &name, const QString &ref, const QString &address, const QString &uuid,
                  const QString &engineExtra)
{
    return QString("<DEVICE><ENGINE><TYPE model=\"%1\">Device</TYPE><NAME translate=\"true\">%2</NAME>"
                   "<SAVE_REF_ID>%3</SAVE_REF_ID>%6</ENGINE><WORKSPACE><LOGICAL><DEVCLUSTERID>1-1</DEVCLUSTERID>"
                   "<DEV_ADDR>%4</DEV_ADDR></LOGICAL><PHYSICAL>%7,%5</PHYSICAL>"
                   "<PHYSICAL_CPUR><PARENT_PATH>{city},{home},{office},{closet}</PARENT_PATH><CONTAINER_ID>{rack}</CONTAINER_ID></PHYSICAL_CPUR>"
                   "</WORKSPACE></DEVICE>")
        .arg(model, name, ref, address, uuid, engineExtra, kPath);
}

QString consistentXml()
{
    const QString router = "<SERIALNUMBER>FTX1524EKVV-</SERIALNUMBER><MODULE><TYPE>eNonRemovableModule</TYPE>"
                           "<SLOT><TYPE>eNonRemovableModule</TYPE><MODULE><TYPE>eNonRemovableModule</TYPE><MODEL/>"
                           + portXml("eCopperFastEthernet") + portXml("eCopperFastEthernet")
                           + "</MODULE></SLOT></MODULE><RUNNINGCONFIG><LINE>hostname R1</LINE>"
                             "<LINE>license udi pid CISCO1841 sn FTX1524EKVV-</LINE></RUNNINGCONFIG>";
    const QString pc = "<MODULE><TYPE>eNonRemovableModule</TYPE><SLOT><TYPE>ePtHostModule</TYPE><MODULE><TYPE>ePtHostModule</TYPE>"
                       "<MODEL>PT-HOST-NM-1CFE</MODEL>"
                       + portXml("eCopperFastEthernet")
                       + "</MODULE></SLOT></MODULE><DHCP_CLIENT><PORT_DATA_MAP><PORT_DATA_ENTRY><PORT>FastEthernet0</PORT>"
                         "</PORT_DATA_ENTRY></PORT_DATA_MAP></DHCP_CLIENT>";
    const QString rack = nodeXml("Rack", "{rack}", 4, nodeXml("R1", "{r1}", 6) + nodeXml("PC0", "{pc0}", 6));
    const QString places = nodeXml("Intercity", "{city}", 0,
        nodeXml("Home City", "{home}", 1,
            nodeXml("Corporate Office", "{office}", 2, nodeXml("Main Wiring Closet", "{closet}", 3, rack))));
    const QString xml = "<PACKETTRACER5><NETWORK><DEVICES>" + deviceXml("1841", "R1", "save-ref-id:1", "1111", "{r1}", router)
        + deviceXml("PC-PT", "PC0", "save-ref-id:2", "2222", "{pc0}", pc)
        + "</DEVICES><LINKS><LINK><TYPE>eCopper</TYPE><CABLE><FROM>save-ref-id:1</FROM><PORT>FastEthernet0/0</PORT>"
          "<TO>save-ref-id:2</TO><PORT>FastEthernet0</PORT><FROM_DEVICE_MEM_ADDR>1111</FROM_DEVICE_MEM_ADDR>"
          "<TO_DEVICE_MEM_ADDR>2222</TO_DEVICE_MEM_ADDR></CABLE></LINK></LINKS></NETWORK>"
          "<PHYSICALWORKSPACE><HOMERACK>" + QString(kPath) + "</HOMERACK>" + places + "</PHYSICALWORKSPACE>"
          "<CLUSTERS><ROOTCLUSTER><NAME>Root</NAME><CLUSTERID>1-1</CLUSTERID></ROOTCLUSTER></CLUSTERS>"
          "<GEOVIEW_GRAPHICSITEMS><ParentPhyObject><Path>{city},{home}</Path><GeoConnectionItems><GEOCONNECTIONITEM>"
          "<PhysicalObject1>{city},{home},{office}</PhysicalObject1><PhysicalObject2>{city},{home}</PhysicalObject2>"
          "</GEOCONNECTIONITEM></GeoConnectionItems></ParentPhyObject></GEOVIEW_GRAPHICSITEMS>"
          "<EXT_PORT_MGR><CONTEXT><PORT_TYPE>NETCON</PORT_TYPE><DEV_NAME>R1</DEV_NAME><PORT>58000</PORT></CONTEXT></EXT_PORT_MGR>"
          "</PACKETTRACER5>";
    return xml;
}
std::unique_ptr<ptxml::Element> consistentDocument()
{
    return parseDoc(consistentXml().toUtf8());
}

// Replaces `from` with `to` in the serialised document: one mutation per test row.
using Changes = QList<QPair<QString, QString>>;
std::unique_ptr<ptxml::Element> mutated(const Changes &changes)
{
    QString xml = consistentXml();
    for (const auto &[from, to] : changes) {
        if (!xml.contains(from))
            qFatal("mutation does not apply: %s", qPrintable(from));
        xml.replace(from, to);
    }
    return parseDoc(xml.toUtf8());
}
} // namespace

class TestPktCheck : public QObject {
    Q_OBJECT
private slots:
    void consistentDocumentPasses()
    {
        const QStringList problems = ptConsistencyProblems(*consistentDocument());
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void findsEachProblem_data()
    {
        QTest::addColumn<Changes>("changes");
        QTest::addColumn<QString>("problem");
        QTest::newRow("duplicate reference")
            << Changes{{"save-ref-id:2", "save-ref-id:1"}} << "two devices share the reference save-ref-id:1";
        QTest::newRow("duplicate address")
            << Changes{{"2222", "1111"}} << "two devices share the memory address 1111";
        QTest::newRow("cable to nowhere")
            << Changes{{"<TO>save-ref-id:2</TO>", "<TO>save-ref-id:9</TO>"}}
            << "the cable from R1 FastEthernet0/0 names a device that does not exist";
        QTest::newRow("unknown port")
            << Changes{{"<PORT>FastEthernet0/0</PORT>", "<PORT>GigabitEthernet0/9</PORT>"}}
            << "the cable from R1 GigabitEthernet0/9 names a port R1 does not have";
        QTest::newRow("wrong memory address")
            << Changes{{"<TO_DEVICE_MEM_ADDR>2222", "<TO_DEVICE_MEM_ADDR>2223"}}
            << "the cable from R1 FastEthernet0/0 gives a wrong memory address for PC0";
        QTest::newRow("unknown place")
            << Changes{{"{closet},{rack},{r1}</PHYSICAL>", "{closet},{rack},{nowhere}</PHYSICAL>"}}
            << "R1's place in the physical view points nowhere";
        QTest::newRow("other container")
            << Changes{{"{rack},{r1}</PHYSICAL><PHYSICAL_CPUR><PARENT_PATH>{city},{home},{office},{closet}</PARENT_PATH>",
                        "{rack},{r1}</PHYSICAL><PHYSICAL_CPUR><PARENT_PATH>{city},{home},{office}</PARENT_PATH>"}}
            << "R1's place in the physical view does not match its container";
        QTest::newRow("node name")
            << Changes{{"<NAME translate=\"true\">R1</NAME><CHILDREN></CHILDREN>", "<NAME translate=\"true\">Router6</NAME><CHILDREN></CHILDREN>"}}
            << "R1 is called Router6 in the physical view";
        QTest::newRow("unknown cluster")
            << Changes{{"<DEVCLUSTERID>1-1</DEVCLUSTERID><DEV_ADDR>1111", "<DEVCLUSTERID>7-7</DEVCLUSTERID><DEV_ADDR>1111"}}
            << "R1 is in a cluster that does not exist";
        QTest::newRow("unknown external port device")
            << Changes{{"<DEV_NAME>R1</DEV_NAME>", "<DEV_NAME>Ghost</DEV_NAME>"}}
            << "the port settings of a device named Ghost name a device that does not exist";
        QTest::newRow("serial")
            << Changes{{"<SERIALNUMBER>FTX1524EKVV-", "<SERIALNUMBER>FTX1524XXXX-"}}
            << "R1's serial number does not match its license line";
        QTest::newRow("DHCP port")
            << Changes{{"<PORT>FastEthernet0</PORT></PORT_DATA_ENTRY>", "<PORT>Wireless0</PORT></PORT_DATA_ENTRY>"}}
            << "PC0's DHCP settings name a port it does not have";
        QTest::newRow("home rack")
            << Changes{{"<HOMERACK>{city},{home},{office},{closet},{rack}", "<HOMERACK>{city},{home},{office},{closet},{gone}"}}
            << "the home rack points nowhere";
        QTest::newRow("geographic line")
            << Changes{{"<Path>{city},{home}</Path>", "<Path>{city},{gone}</Path>"}}
            << "a line in the geographic view points nowhere";
    }
    void findsEachProblem()
    {
        QFETCH(Changes, changes);
        QFETCH(QString, problem);
        const QStringList problems = ptConsistencyProblems(*mutated(changes));
        QCOMPARE(problems, QStringList{problem});
    }

    void stripsPersonalData()
    {
        const auto root = parseDoc(
            "<PACKETTRACER5><NETWORK><DESCRIPTION>desc</DESCRIPTION><DEVICES><DEVICE/><DEVICE/></DEVICES></NETWORK>"
            "<OPTIONS><RECENT_FILES><FILE>/Users/jane/Desktop/a.pkt</FILE><FILE>C:\\Users\\jane\\b.pkt</FILE>"
            "<FILE>\\\\nas\\share\\c.pkt</FILE></RECENT_FILES>"
            "<LAST_LOGON_TIME>1789682520</LAST_LOGON_TIME><LAST_LOGIN_SERVER>CNL_Worldwide</LAST_LOGIN_SERVER>"
            "<APP_WIN_WIDTH>861</APP_WIN_WIDTH></OPTIONS>"
            "<COMMAND_LOGS><LOG>x</LOG></COMMAND_LOGS>"
            "<PHYSICALWORKSPACE><CONTAINER><NOTES>my notes</NOTES></CONTAINER></PHYSICALWORKSPACE>"
            "<USER_PROFILE><NAME>Jane</NAME><EMAIL>j@x.org</EMAIL><ADDITIONAL_INFO/></USER_PROFILE></PACKETTRACER5>");
        QVERIFY(ptPrivacyProblems(*root).size() >= 8);
        ptStripPersonalData(*root);
        const QStringList left = ptPrivacyProblems(*root);
        QVERIFY2(left.isEmpty(), qPrintable(left.join('\n')));
        const auto *options = root->child(u"OPTIONS");
        QVERIFY(options->child(u"RECENT_FILES")->children.empty());
        QCOMPARE(options->textOf(u"LAST_LOGON_TIME"), QString("0"));
        QCOMPARE(options->textOf(u"APP_WIN_WIDTH"), QString("1024"));
        QCOMPARE(root->child(u"USER_PROFILE")->textOf(u"NAME"), QString("Guest"));
        QCOMPARE(root->child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE").size(), size_t(2));
        QVERIFY(!options->find(u"APP_WIN_HEIGHT")); // not created when absent
    }

    void findsRealPathShapes_data()
    {
        QTest::addColumn<QString>("text");
        for (const char *s : {"C:\\Users\\a", "C:/Temp/x", "\\\\server\\share", "/Users/bob/x", "/home/bob/x", "~/lab.pkt"})
            QTest::newRow(s) << QString::fromLatin1(s);
    }
    void findsRealPathShapes()
    {
        QFETCH(QString, text);
        const auto root = parseDoc(deviceDoc(text));
        const QStringList problems = ptPrivacyProblems(*root);
        QCOMPARE(problems.size(), 1);
        QVERIFY2(problems[0].contains(root->find(u"NOTE")->path()), qPrintable(problems[0]));
    }

    void passesScriptEscapes()
    {
        for (const QString &text : {QString(R"(var r = /\s+/;)"), QString(R"(s.replace(/\\/g, '/'))"), QString(R"("\\s")")}) {
            const auto root = parseDoc(deviceDoc(text));
            const QStringList problems = ptPrivacyProblems(*root);
            QVERIFY2(problems.isEmpty(), qPrintable(text + " -> " + problems.join('\n')));
        }
    }

    void usesTheDenyList()
    {
        const auto root = parseDoc(deviceDoc("acme school lab"));
        QVERIFY(ptPrivacyProblems(*root).isEmpty());
        QCOMPARE(ptPrivacyProblems(*root, {"Acme School"}).size(), 1);

        QTemporaryFile file;
        QVERIFY(file.open());
        file.write("# names\n\nAcme School\n");
        file.close();
        const QByteArray configured = qgetenv("NETSIM_PRIVATE_STRINGS"); // ./bt.sh sets the real deny-list
        qputenv("NETSIM_PRIVATE_STRINGS", file.fileName().toUtf8());
        QCOMPARE(ptPrivateStrings(), QStringList{"Acme School"});
        qunsetenv("NETSIM_PRIVATE_STRINGS");
        QVERIFY(ptPrivateStrings().isEmpty());
        if (!configured.isEmpty())
            qputenv("NETSIM_PRIVATE_STRINGS", configured);
    }

    // Every Packet Tracer file in the repository passes the gate, with the local deny-list when set.
    void shippedFilesArePrivate()
    {
        const QString source = QStringLiteral(NETSIM_SOURCE_DIR);
        const QStringList privateStrings = ptPrivateStrings();
        QStringList library;
        for (const QString &folder : {source + "/resources/pt-library", source + "/examples"}) {
            const QDir dir(folder);
            for (const QString &name : dir.entryList({"*.pkt"}, QDir::Files, QDir::Name)) {
                if (folder.endsWith("pt-library"))
                    library << name;
                QFile file(dir.filePath(name));
                QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(name));
                QByteArray xml;
                const Result decoded = decodePktFile(file.readAll(), &xml);
                QVERIFY2(decoded.ok, qPrintable(name + ": " + decoded.error));
                const auto root = parseDoc(xml);
                const QStringList problems = ptPrivacyProblems(*root, privateStrings);
                QVERIFY2(problems.isEmpty(), qPrintable(name + ":\n" + problems.join('\n')));
            }
        }
        QVERIFY2(library.size() >= 2, qPrintable(library.join(", ")));
        QVERIFY(library.contains("base.pkt"));
    }
};

QTEST_APPLESS_MAIN(TestPktCheck)
#include "tst_pktcheck.moc"
