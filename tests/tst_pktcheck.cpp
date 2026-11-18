#include "core/pktcheck.h"
#include "core/ptxml.h"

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
} // namespace

class TestPktCheck : public QObject {
    Q_OBJECT
private slots:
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
        qputenv("NETSIM_PRIVATE_STRINGS", file.fileName().toUtf8());
        QCOMPARE(ptPrivateStrings(), QStringList{"Acme School"});
        qunsetenv("NETSIM_PRIVATE_STRINGS");
        QVERIFY(ptPrivateStrings().isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestPktCheck)
#include "tst_pktcheck.moc"
