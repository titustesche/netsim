#include "core/pktports.h"
#include "core/ptcatalog.h"
#include "core/ptxml.h"

#include <QDir>
#include <QHash>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>
#include <algorithm>
#include <functional>

using namespace sim;

namespace {

QStringList names(const std::vector<PtPortLayout> &ports)
{
    QStringList result;
    for (const PtPortLayout &port : ports)
        result << port.name;
    return result;
}

// Interface names that are not a PORT of the module tree: subinterfaces, virtual interfaces,
// console lines and the pins of IoT components. Same list as tools/pt/extract_catalog.py.
bool isPortName(const QString &name)
{
    static const QRegularExpression notPort(
        "\\.|^(Vlan|Loopback|Tunnel|Port-channel|PRP-channel|Dialer|Virtual-Template|Virtual-Access|"
        "VirtualPortGroup|Null|BVI|NVI|Async|Console|Auxiliary|wlan-ap|Wlan-GigabitEthernet)|^[AD]\\d+$");
    return !name.isEmpty() && !notPort.match(name).hasMatch();
}

} // namespace

class TestPtCatalog : public QObject {
    Q_OBJECT
private slots:
    void knowsTheUsersModels()
    {
        const PtModelLayout *router = findPtModel("1841");
        QVERIFY(router);
        QCOMPARE(router->ptType, QString("Router"));
        QVERIFY(router->namesComplete);
        QCOMPARE(names(router->builtIn), QStringList({"FastEthernet0/0", "FastEthernet0/1"}));
        for (const PtPortLayout &port : router->builtIn)
            QCOMPARE(port.ptType, QString("eCopperFastEthernet"));
        QCOMPARE(int(router->moduleSlots.size()), 2);
        QCOMPARE(router->moduleSlots[0].ptType, QString("eInterfaceCard"));
        QCOMPARE(router->moduleSlots[0].label, QString("0/0"));
        QCOMPARE(router->moduleSlots[1].ptType, QString("eInterfaceCard"));
        QCOMPARE(router->moduleSlots[1].label, QString("0/1"));
        QCOMPARE(router->defaultModules, std::vector<QString>({"", ""}));
        QCOMPARE(router->evidenceVersion, 9);
        const auto verified = [](const PtModelLayout *model, const QString &module) {
            return std::find(model->verifiedModules.begin(), model->verifiedModules.end(), module)
                   != model->verifiedModules.end();
        };
        QVERIFY(verified(router, "WIC-2T"));
        QVERIFY(verified(router, "WIC-1T"));
        // No file shows a WIC-2T's ports named on a 2621XM, so the 1841's names are not borrowed.
        const PtModelLayout *router2600 = findPtModel("2621XM");
        QVERIFY(router2600);
        QVERIFY(!verified(router2600, "WIC-2T"));

        const PtModuleLayout *serial = findPtModule("WIC-2T");
        QVERIFY(serial);
        QCOMPARE(names(serial->ports), QStringList({"Serial%1/0", "Serial%1/1"}));
        QVERIFY(serial->portsKnown);
        // Seen only in templates, which carry no PORTs: not the same as a portless cover.
        const PtModuleLayout *switchModule = findPtModule("NM-ESW-161");
        QVERIFY(switchModule);
        QVERIFY(!switchModule->portsKnown);
        QVERIFY(switchModule->ports.empty());

        const PtModelLayout *sw = findPtModel("2950-24");
        QVERIFY(sw);
        QStringList expected;
        for (int n = 1; n <= 24; ++n)
            expected << QString("FastEthernet0/%1").arg(n);
        QCOMPARE(names(sw->builtIn), expected);

        const PtModuleLayout *card = findPtModule("PT-HOST-NM-1CFE");
        QVERIFY(card);
        QCOMPARE(names(card->ports), QStringList({"FastEthernet%1"}));
        const PtModelLayout *pc = findPtModel("PC-PT");
        QVERIFY(pc);
        bool hostSlot = false;
        for (size_t i = 0; i < pc->moduleSlots.size(); ++i) {
            if (pc->moduleSlots[i].ptType == "ePtHostModule" && pc->moduleSlots[i].label == "0") {
                hostSlot = true;
                QCOMPARE(pc->defaultModules[i], QString("PT-HOST-NM-1CFE"));
            }
        }
        QVERIFY(hostSlot);
    }

    void libraryFactsWin()
    {
        const auto verified = [](const char *model, const char *module) {
            const PtModelLayout *layout = findPtModel(model);
            return layout
                   && std::find(layout->verifiedModules.begin(), layout->verifiedModules.end(), QString(module))
                          != layout->verifiedModules.end();
        };
        // The library's 2950T-24 names its two uplinks in its configuration.
        const PtModelLayout *sw = findPtModel("2950T-24");
        QVERIFY(sw);
        const QStringList builtIn = names(sw->builtIn);
        QVERIFY(builtIn.size() >= 2);
        QCOMPARE(builtIn.mid(builtIn.size() - 2), QStringList({"GigabitEthernet0/1", "GigabitEthernet0/2"}));

        // Defaults are the fitted modules of the template device picked by the design §2 rule.
        const PtModelLayout *ml = findPtModel("3650-24PS");
        QVERIFY(ml);
        QCOMPARE(ml->defaultModules,
                 std::vector<QString>({"", "", "", "", "AC-POWER-SUPPLY", "POWER-COVER-PLATE"}));
        const PtModelLayout *ie = findPtModel("IE-9320");
        QVERIFY(ie);
        QVERIFY(!ie->defaultModules.empty());
        QCOMPARE(ie->defaultModules[0], QString("9320-AC-POWER-SUPPLY"));
        for (size_t i = 1; i < ie->defaultModules.size(); ++i)
            QCOMPARE(ie->defaultModules[i], QString());
        QVERIFY(verified("IE-9320", "GLC-TE")); // seen only in samples, still kept
        // PT8200's template is the empty Router0 of Network Devices, not a modules.pkt one with an SFP.
        const PtModelLayout *pt8200 = findPtModel("PT8200");
        QVERIFY(pt8200);
        for (const QString &module : pt8200->defaultModules)
            QCOMPARE(module, QString());

        const PtModuleLayout *sfp = findPtModule("HWIC-1GE-SFP");
        QVERIFY(sfp);
        QVERIFY(sfp->portsKnown);
        QCOMPARE(names(sfp->ports), QStringList({"GigabitEthernet%1/0"}));
        QCOMPARE(sfp->ports[0].ptType, QString("eFiberGigabitEthernet"));
        const PtModuleLayout *nim = findPtModule("NIM-2T");
        QVERIFY(nim);
        QVERIFY(nim->portsKnown);
        QCOMPARE(names(nim->ports), QStringList({"Serial%1/0", "Serial%1/1"}));
        for (const PtPortLayout &port : nim->ports)
            QCOMPARE(port.ptType, QString("eSmartSerial"));

        for (const char *model : {"1941", "2911"}) {
            QVERIFY2(verified(model, "HWIC-2T"), model);
            QVERIFY2(verified(model, "HWIC-1GE-SFP"), model);
        }
        QVERIFY(verified("ISR4331", "NIM-2T"));
        QVERIFY(verified("PT8200", "NIM-2T"));
        QVERIFY(verified("1841", "WIC-2T"));
        QVERIFY(verified("1841", "WIC-1T"));
    }

    void libraryFlags()
    {
        for (const char *id : {"2911", "3650-24PS", "IE-9320", "IE-3400"}) {
            const PtModelLayout *model = findPtModel(id);
            QVERIFY2(model, id);
            QVERIFY2(model->inLibrary, id);
        }
        for (const char *id : {"WIC-2T", "WIC-1T", "HWIC-2T", "AC-POWER-SUPPLY"}) {
            const PtModuleLayout *module = findPtModule(id);
            QVERIFY2(module, id);
            QVERIFY2(module->inLibrary, id);
        }
        const PtModelLayout *model = findPtModel("IE-9320-26S2C");
        QVERIFY(model);
        QVERIFY(!model->inLibrary);
        for (const char *id : {"NM-4A/S", "NM-2E2W", "WIC-1ENET"}) {
            const PtModuleLayout *module = findPtModule(id);
            QVERIFY2(module, id);
            QVERIFY2(!module->inLibrary, id);
        }
    }

    void namesAnEighteenFortyOne()
    {
        const auto port = [](const char *type) { return QByteArray("<PORT><TYPE>") + type + "</TYPE></PORT>"; };
        const auto card = [&](const char *model, int ports) {
            QByteArray xml = QByteArray("<SLOT><TYPE>eInterfaceCard</TYPE><MODULE><TYPE>eInterfaceCard</TYPE><MODEL>")
                             + model + "</MODEL>";
            for (int i = 0; i < ports; ++i)
                xml += port("eSerial");
            return xml + "</MODULE></SLOT>";
        };
        const QByteArray xml = "<ENGINE><TYPE model=\"1841\">Router</TYPE><MODULE>" + card("WIC-2T", 2)
                               + card("WIC-1T", 1) + port("eCopperFastEthernet") + port("eCopperFastEthernet")
                               + "</MODULE></ENGINE>";
        QString error;
        const auto engine = ptxml::parse(xml, &error);
        QVERIFY2(engine, qPrintable(error));
        QStringList produced;
        QList<int> slotIndexes;
        for (const PtPortRef &ref : ptPortNames(*engine)) {
            produced << ref.name;
            slotIndexes << ref.slotIndex;
            QVERIFY(ref.port);
        }
        QCOMPARE(produced, QStringList({"Serial0/0/0", "Serial0/0/1", "Serial0/1/0", "FastEthernet0/0", "FastEthernet0/1"}));
        QCOMPARE(slotIndexes, QList<int>({0, 0, 1, -1, -1}));
        QCOMPARE(ptFittedModules(*engine), std::vector<QString>({"WIC-2T", "WIC-1T"}));
    }

    void leavesUnofferedAndUnmatchedPortsUnnamed()
    {
        // WIC-2T is not verified for a 2621XM, and a third built-in PORT has no name to take.
        const QByteArray xml =
            "<ENGINE><TYPE model=\"2621XM\">Router</TYPE><MODULE>"
            "<PORT><TYPE>eCopperFastEthernet</TYPE></PORT><PORT><TYPE>eCopperFastEthernet</TYPE></PORT>"
            "<PORT><TYPE>eCopperFastEthernet</TYPE></PORT>"
            "<SLOT><TYPE>eInterfaceCard</TYPE><MODULE><TYPE>eInterfaceCard</TYPE><MODEL>WIC-2T</MODEL>"
            "<PORT><TYPE>eSerial</TYPE></PORT></MODULE></SLOT></MODULE></ENGINE>";
        QString error;
        const auto engine = ptxml::parse(xml, &error);
        QVERIFY2(engine, qPrintable(error));
        const auto refs = ptPortNames(*engine);
        QCOMPARE(refs.size(), size_t(4));
        QVERIFY(!refs[0].name.isEmpty());
        QVERIFY(refs[2].name.isEmpty());
        QVERIFY(refs[3].name.isEmpty());
        QCOMPARE(refs[3].slotIndex, 0);
    }

    void namesAPcHostModule()
    {
        const QByteArray xml =
            "<ENGINE><TYPE model=\"PC-PT\">Pc</TYPE><MODULE>"
            "<SLOT><TYPE>ePtHostModule</TYPE><MODULE><TYPE>ePtHostModule</TYPE><MODEL>PT-HOST-NM-1CFE</MODEL>"
            "<PORT><TYPE>eCopperFastEthernet</TYPE></PORT></MODULE></SLOT></MODULE></ENGINE>";
        QString error;
        const auto engine = ptxml::parse(xml, &error);
        QVERIFY2(engine, qPrintable(error));
        const auto refs = ptPortNames(*engine);
        QCOMPARE(refs.size(), size_t(1));
        QCOMPARE(refs[0].name, QString("FastEthernet0"));
        QCOMPARE(refs[0].ptType, QString("eCopperFastEthernet"));
        QCOMPARE(refs[0].slotIndex, 0);
    }

    void lookupIgnoresUnknownIds()
    {
        QVERIFY(!findPtModel("Router-Generic"));
        QVERIFY(!findPtModule("NIC-FE"));
        for (const PtModelLayout &model : ptModelLayouts())
            QCOMPARE(model.defaultModules.size(), model.moduleSlots.size());
    }

    void namesMatchSamples()
    {
        const QString dir = qEnvironmentVariable("PKT_SAMPLES_DIR");
        if (dir.isEmpty())
            QSKIP("set PKT_SAMPLES_DIR to a directory of decoded Packet Tracer XML files");
        const QStringList files = QDir(dir).entryList({"*.xml"}, QDir::Files, QDir::Name);
        QVERIFY2(!files.isEmpty(), qPrintable("no *.xml in " + dir));
        int checkedDevices = 0;
        QStringList failures;
        for (const QString &fileName : files) {
            QFile file(QDir(dir).filePath(fileName));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QString error;
            const auto root = ptxml::parse(file.readAll(), &error);
            QVERIFY2(root, qPrintable(fileName + ": " + error));
            if (root->textOf(u"VERSION").section('.', 0, 0).toInt() < 9)
                continue;
            const ptxml::Element *devices = root->find(u"DEVICES");
            if (!devices)
                continue;
            const std::vector<ptxml::Element *> deviceList = devices->all(u"DEVICE");

            // Names in use per device: its interface lines and the cable ends at it.
            std::vector<QSet<QString>> used(deviceList.size());
            QHash<QString, int> byRef;
            for (size_t i = 0; i < deviceList.size(); ++i) {
                const ptxml::Element *engine = deviceList[i]->child(u"ENGINE");
                byRef.insert(QString::number(i), int(i)); // files of versions 5-7: list positions
                if (const QString ref = engine->textOf(u"SAVE_REF_ID"); !ref.isEmpty())
                    byRef.insert(ref, int(i));
                if (const ptxml::Element *config = engine->child(u"RUNNINGCONFIG")) {
                    for (const ptxml::Element *line : config->all(u"LINE")) {
                        if (line->text.startsWith("interface "))
                            used[i].insert(line->text.section(' ', 1, 1).trimmed());
                    }
                }
            }
            if (const ptxml::Element *links = root->find(u"LINKS")) {
                for (const ptxml::Element *link : links->all(u"LINK")) {
                    const ptxml::Element *cable = link->child(u"CABLE");
                    if (!cable)
                        continue;
                    int end = -1;
                    for (const auto &child : cable->children) {
                        if (child->name == "FROM" || child->name == "TO")
                            end = byRef.value(child->text.trimmed(), -1);
                        else if (child->name == "PORT" && end >= 0)
                            used[size_t(end)].insert(child->text.trimmed());
                    }
                }
            }

            for (size_t i = 0; i < deviceList.size(); ++i) {
                const ptxml::Element *engine = deviceList[i]->child(u"ENGINE");
                const ptxml::Element *type = engine->child(u"TYPE");
                const PtModelLayout *model = type ? findPtModel(type->attribute(u"model")) : nullptr;
                if (!model || !model->namesComplete)
                    continue;
                ++checkedDevices;
                QStringList produced;
                for (const PtPortRef &port : ptPortNames(*const_cast<ptxml::Element *>(engine)))
                    produced << port.name;
                for (const QString &name : used[i]) {
                    if (isPortName(name) && !produced.contains(name))
                        failures << QString("%1: %2 (%3) %4 not in [%5]")
                                        .arg(fileName, engine->textOf(u"NAME"), model->id, name, produced.join(", "));
                }
            }
        }
        QVERIFY(checkedDevices > 0);
        QVERIFY2(failures.isEmpty(), qPrintable(failures.mid(0, 20).join('\n')));
    }
};

QTEST_GUILESS_MAIN(TestPtCatalog)
#include "tst_ptcatalog.moc"
