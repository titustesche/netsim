#include "core/pktcheck.h"
#include "core/pktfile.h"
#include "core/pktimport.h"
#include "core/pktlibrary.h"
#include "core/ptxml.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace sim;

namespace {

// ---- synthetic Packet Tracer 9 documents, laid out as the library files are: HOMERACK names the
// wiring closet, racks hang below it, every rack has a Power Distribution Device ----
const QString kCloset = "{city},{home},{office},{closet}";

QString nodeXml(const QString &name, const QString &uuid, int type, const QString &children = {}, const QString &extra = {})
{
    return QString("<NODE><TYPE>%3</TYPE><NAME translate=\"true\">%1</NAME>%5<CHILDREN>%4</CHILDREN><UUID_STR>%2</UUID_STR></NODE>")
        .arg(name, uuid)
        .arg(type)
        .arg(children, extra);
}
QString environmentXml()
{
    return "<ENVIRONMENT><TIME_IN_SECONDS>78780</TIME_IN_SECONDS><KEYFRAMES><KEYFRAME><TIME>0</TIME>"
           "<ENVIRONMENT_OPTIONS><ENVIRONMENT_OPTION><ID>Alpha</ID><VALUE>7</VALUE></ENVIRONMENT_OPTION>"
           "</ENVIRONMENT_OPTIONS></KEYFRAME></KEYFRAMES></ENVIRONMENT>";
}
// A device in `container` (a rack below the closet, or the office itself).
QString deviceXml(const QString &type, const QString &model, const QString &name, int ref, const QString &uuid, const QString &rack)
{
    const QString parent = rack.isEmpty() ? "{city},{home},{office}" : kCloset;
    const QString container = rack.isEmpty() ? "{office}" : rack;
    const QString physical = (rack.isEmpty() ? parent : parent + "," + rack) + "," + uuid;
    return QString("<DEVICE><ENGINE><TYPE model=\"%2\">%1</TYPE><NAME translate=\"true\">%3</NAME>"
                   "<SAVE_REF_ID>save-ref-id:%4</SAVE_REF_ID></ENGINE><WORKSPACE><LOGICAL><DEVCLUSTERID>1-1</DEVCLUSTERID>"
                   "<DEV_ADDR>%4%4%4</DEV_ADDR></LOGICAL><PHYSICAL>%5</PHYSICAL><PHYSICAL_CPUR><PARENT_PATH>%6</PARENT_PATH>"
                   "<CONTAINER_ID>%7</CONTAINER_ID></PHYSICAL_CPUR></WORKSPACE></DEVICE>")
        .arg(type, model, name)
        .arg(ref)
        .arg(physical, parent, container);
}
QString pdd(const QString &name, int ref, const QString &uuid, const QString &rack)
{
    return deviceXml("Power Distribution Device", "Power Distribution Device", name, ref, uuid, rack);
}

// One rack with a PDD and a router; with `full`, a second rack with its own PDD, a PC in the office,
// an industrial control panel, a cable, a PDU, a drawing, a geographic line, an external port
// context and a sub-cluster as well.
QByteArray documentXml(bool full, bool personal)
{
    QString devices = pdd("Power Distribution Device0", 1, "{pdd0}", "{rack1}") + deviceXml("Router", "1941", "Router0", 2, "{r0}", "{rack1}");
    QString rack1 = nodeXml("Power Distribution Device0", "{pdd0}", 6) + nodeXml("Router0", "{r0}", 6);
    QString closet = nodeXml("Rack", "{rack1}", 4, rack1);
    QString office;
    if (full) {
        devices += pdd("Power Distribution Device1", 3, "{pdd1}", "{rack2}") + deviceXml("Pc", "PC-PT", "PC0", 4, "{pc0}", {});
        closet += nodeXml("Rack", "{rack2}", 4, nodeXml("Power Distribution Device1", "{pdd1}", 6));
        office = nodeXml("PC0", "{pc0}", 6)
            + nodeXml("Main Industrial Control Panel", "{icp}", 12,
                      nodeXml("ICP Cabinet", "{cab}", 13, {}, "<ICP_ITEMS><ICP_ITEM><ID>x</ID></ICP_ITEM></ICP_ITEMS>"), environmentXml());
    }
    const QString places = nodeXml("Intercity", "{city}", 0,
        nodeXml("Home City", "{home}", 1,
            nodeXml("Corporate Office", "{office}", 2, office + nodeXml("Main Wiring Closet", "{closet}", 3, closet, environmentXml()),
                    environmentXml()),
            environmentXml()),
        environmentXml());
    const QString links = full ? "<LINK><TYPE>eCopper</TYPE><CABLE><FROM>save-ref-id:2</FROM><PORT>GigabitEthernet0/0</PORT>"
                                 "<TO>save-ref-id:4</TO><PORT>FastEthernet0</PORT></CABLE></LINK>"
                               : QString();
    const QString pdus = full ? "<PDU><SOURCE>save-ref-id:4</SOURCE><DESTINATION device=\"save-ref-id:2\"/></PDU>" : QString();
    const QString subCluster = full ? "<CLUSTERS><CLUSTER><NAME>Sub</NAME><CLUSTERID>2-2</CLUSTERID></CLUSTER></CLUSTERS>" : QString();
    const QString geo = full ? "<ParentPhyObject><Path>{city},{home}</Path><GeoConnectionItems><GEOCONNECTIONITEM>"
                               "<PhysicalObject1>{city},{home},{office}</PhysicalObject1><PhysicalObject2>{city},{home}</PhysicalObject2>"
                               "</GEOCONNECTIONITEM></GeoConnectionItems></ParentPhyObject>"
                             : QString();
    const QString recent = personal ? "<FILE>/Users/jane/Desktop/a.pkt</FILE><FILE>C:\\Users\\jane\\b.pkt</FILE>" : QString();
    const QString xml = "<PACKETTRACER5><VERSION>9.0.1.0858</VERSION><NETWORK><DEVICES>" + devices + "</DEVICES><LINKS>" + links
        + "</LINKS><DESCRIPTION>" + (personal ? "Jane's lab" : "") + "</DESCRIPTION></NETWORK>"
        + "<SCENARIOSET><SCENARIO><NAME>Scenario 0</NAME>" + pdus + "</SCENARIO></SCENARIOSET>"
        + "<OPTIONS><MULTIUSER/><IPC_MANAGER/><RECENT_FILES>" + recent + "</RECENT_FILES><SCRIPT_MODULE_MANAGER/>"
        + "<LAST_LOGON_TIME>" + (personal ? "1789682520" : "0") + "</LAST_LOGON_TIME><USER_APP_MANAGER/>"
        + "<LAST_LOGIN_SERVER>" + (personal ? "CNL_Worldwide" : "") + "</LAST_LOGIN_SERVER></OPTIONS>"
        + "<PHYSICALWORKSPACE><HOMERACK>" + kCloset + "</HOMERACK>" + places + "<NOTES>" + (personal ? "my notes" : "")
        + "</NOTES></PHYSICALWORKSPACE><FILTERS><ACL_FILTERS/></FILTERS>"
        + "<CLUSTERS><ROOTCLUSTER><NAME>Root</NAME><CLUSTERID>1-1</CLUSTERID>" + subCluster + "</ROOTCLUSTER></CLUSTERS>"
        + "<LINES>" + (full ? "<LINE><X1>0</X1></LINE>" : "") + "</LINES><RECTANGLES/><ELLIPSES/><POLYGONS/>"
        + "<USER_PROFILE><NAME>" + (personal ? "Jane" : "Guest") + "</NAME><EMAIL>" + (personal ? "j@x.org" : "")
        + "</EMAIL><ADDITIONAL_INFO/></USER_PROFILE><MULTIUSER/><GEOVIEW_GRAPHICSITEMS>" + geo
        + "</GEOVIEW_GRAPHICSITEMS><SCRIPT_MODULE/><COMMAND_LOGS>" + (personal ? "<LOG>x</LOG>" : "") + "</COMMAND_LOGS>"
        + "<EXT_PORT_MGR>" + (full ? "<CONTEXT><PORT_TYPE>NETCON</PORT_TYPE><DEV_NAME>Router0</DEV_NAME></CONTEXT>" : "")
        + "</EXT_PORT_MGR></PACKETTRACER5>";
    return xml.toUtf8();
}

std::unique_ptr<ptxml::Element> parseDoc(const QByteArray &xml)
{
    QString error;
    auto root = ptxml::parse(xml, &error);
    if (!root)
        qFatal("test document does not parse: %s", qPrintable(error));
    return root;
}

std::unique_ptr<ptxml::Element> readPkt(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;
    QByteArray xml;
    if (!decodePktFile(file.readAll(), &xml).ok)
        return nullptr;
    QString error;
    return ptxml::parse(xml, &error);
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

int countNamed(const ptxml::Element &e, QStringView name, const QString &type = {})
{
    int n = (e.name == name && (type.isNull() || e.textOf(u"TYPE") == type)) ? 1 : 0;
    for (const auto &c : e.children)
        n += countNamed(*c, name, type);
    return n;
}

size_t deviceCount(const ptxml::Element &root)
{
    return root.child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE").size();
}

} // namespace

class TestPktLibrary : public QObject {
    Q_OBJECT
private slots:
    void makesTheBase()
    {
        const auto source = parseDoc(documentXml(true, false));
        QVERIFY(ptConsistencyProblems(*source).isEmpty());
        QCOMPARE(deviceCount(*source), size_t(4));
        const auto base = ptMakeBaseDocument(*source);
        QVERIFY(base);

        const auto devices = base->child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE");
        QCOMPARE(devices.size(), size_t(1));
        QCOMPARE(devices[0]->child(u"ENGINE")->textOf(u"TYPE"), QString("Power Distribution Device"));
        QCOMPARE(devices[0]->child(u"ENGINE")->textOf(u"NAME"), QString("Power Distribution Device0"));
        QCOMPARE(countNamed(*base, u"LINK"), 0);
        QCOMPARE(countNamed(*base, u"PDU"), 0);
        QVERIFY(base->child(u"LINES")->children.empty());
        QVERIFY(base->child(u"EXT_PORT_MGR")->children.empty());
        QCOMPARE(countNamed(*base, u"GEOCONNECTIONITEM"), 0);
        QCOMPARE(countNamed(*base, u"CLUSTERID"), 1);
        QCOMPARE(countNamed(*base, u"ICP_ITEM"), 0);

        const ptxml::Element &workspace = *base->child(u"PHYSICALWORKSPACE");
        QCOMPARE(countNamed(workspace, u"NODE", "4"), 1);
        QCOMPARE(countNamed(workspace, u"NODE", "6"), 1);
        QCOMPARE(countNamed(workspace, u"NODE", "12"), 0);
        QCOMPARE(countNamed(workspace, u"NODE"), 6); // four places, the rack, the PDD
        QCOMPARE(workspace.textOf(u"HOMERACK"), kCloset);
        QCOMPARE(countNamed(workspace, u"ENVIRONMENT"), 4);
        std::vector<const ptxml::Element *> pending{&workspace};
        while (!pending.empty()) {
            const ptxml::Element *e = pending.back();
            pending.pop_back();
            if (e->name == u"TIME_IN_SECONDS")
                QCOMPARE(e->text, QString("0"));
            if (e->name == u"VALUE")
                QCOMPARE(e->text, QString("7")); // keyframe values stay
            for (const auto &c : e->children)
                pending.push_back(c.get());
        }
        for (const auto *kept : {u"FILTERS", u"MULTIUSER", u"SCRIPT_MODULE", u"VERSION", u"SCENARIOSET"})
            QVERIFY2(base->child(kept), qPrintable(QString::fromUtf16(kept)));
        for (const auto *kept : {u"MULTIUSER", u"IPC_MANAGER", u"SCRIPT_MODULE_MANAGER", u"USER_APP_MANAGER"})
            QVERIFY(base->child(u"OPTIONS")->child(kept));

        const QStringList problems = ptConsistencyProblems(*base);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
        QCOMPARE(deviceCount(*source), size_t(4)); // the source is not touched
    }

    void buildsFromSpacedFolders()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString src = tmp.filePath(QString::fromUtf8("Lab Bibliothek \u00fc"));
        const QString out = tmp.filePath(QString::fromUtf8("Ausgabe \u00fc/pt library"));
        QVERIFY(QDir().mkpath(src + "/round3"));
        const QString umlautName = QString::fromUtf8("Ger\u00e4te & mehr.pkt");
        QVERIFY(writeFile(src + "/a b.pkt", encodePktFile(documentXml(false, true))));
        QVERIFY(writeFile(src + "/" + umlautName, encodePktFile(documentXml(true, false))));
        QVERIFY(writeFile(src + "/README.txt", "notes"));
        QVERIFY(writeFile(src + "/round3/lab.pkt", encodePktFile(documentXml(false, true))));

        QStringList log;
        const Result built = ptBuildLibrary(src, out, "a b.pkt", &log);
        QVERIFY2(built.ok, qPrintable(built.error));
        QCOMPARE(log.size(), 3);

        QStringList names = QDir(out).entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name);
        QStringList expected{"a b.pkt", "base.pkt", umlautName};
        names.sort();
        expected.sort();
        QCOMPARE(names, expected);
        const QHash<QString, size_t> devices{{"a b.pkt", 2}, {umlautName, 4}, {"base.pkt", 1}};
        for (const QString &name : expected) {
            const auto root = readPkt(out + "/" + name);
            QVERIFY2(root, qPrintable(name));
            const QStringList problems = ptPrivacyProblems(*root, {"Jane"});
            QVERIFY2(problems.isEmpty(), qPrintable(name + ": " + problems.join('\n')));
            QCOMPARE(deviceCount(*root), devices.value(name));
        }
    }

    void refusesAPrivateFile()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString src = tmp.filePath("src");
        const QString out = tmp.filePath("out");
        QVERIFY(QDir().mkpath(src));
        QByteArray leaky = documentXml(false, false);
        leaky.replace("<FILTERS><ACL_FILTERS/>", "<FILTERS><ACL_FILTERS>/home/jane/acl.txt</ACL_FILTERS>");
        QVERIFY(writeFile(src + "/base source.pkt", encodePktFile(documentXml(false, true))));
        QVERIFY(writeFile(src + "/leaky.pkt", encodePktFile(leaky)));

        QStringList log;
        const Result built = ptBuildLibrary(src, out, "base source.pkt", &log);
        QVERIFY(!built.ok);
        QVERIFY2(built.error.contains("leaky.pkt") && built.error.contains("ACL_FILTERS"), qPrintable(built.error));
        QVERIFY(log.isEmpty());
        QVERIFY(!QDir(out).exists() || QDir(out).isEmpty());

        QVERIFY(!ptBuildLibrary(src, out, "missing.pkt", &log).ok);
        QVERIFY(!QDir(out).exists() || QDir(out).isEmpty());
    }

    void shippedBaseIsBlank()
    {
        const QString path = QStringLiteral(NETSIM_SOURCE_DIR) + "/resources/pt-library/base.pkt";
        QFile file(path);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
        const QByteArray data = file.readAll();
        QVERIFY2(data.size() < 60 * 1024, qPrintable(QString::number(data.size())));
        QByteArray xml;
        const Result decoded = decodePktFile(data, &xml);
        QVERIFY2(decoded.ok, qPrintable(decoded.error));
        const auto root = parseDoc(xml);

        const auto devices = root->child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE");
        QCOMPARE(devices.size(), size_t(1));
        QCOMPARE(devices[0]->child(u"ENGINE")->textOf(u"TYPE"), QString("Power Distribution Device"));
        QCOMPARE(countNamed(*root->child(u"PHYSICALWORKSPACE"), u"NODE", "4"), 1);
        const QStringList consistency = ptConsistencyProblems(*root);
        QVERIFY2(consistency.isEmpty(), qPrintable(consistency.join('\n')));
        const QStringList privacy = ptPrivacyProblems(*root, ptPrivateStrings());
        QVERIFY2(privacy.isEmpty(), qPrintable(privacy.join('\n')));

        Topology topology;
        const PktImport imported = importPacketTracerXml(xml, topology);
        QVERIFY2(imported.result.ok, qPrintable(imported.result.error));
        QCOMPARE(topology.devices().size(), size_t(0));
    }
};

QTEST_APPLESS_MAIN(TestPktLibrary)
#include "tst_pktlibrary.moc"
