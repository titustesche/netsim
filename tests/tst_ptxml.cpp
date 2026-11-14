#include "core/ptxml.h"

#include <QtTest>

using namespace sim::ptxml;

class TestPtxml : public QObject {
    Q_OBJECT
private slots:
    void roundTripsPacketTracerFormat()
    {
        const QByteArray in = "<PACKETTRACER5>\n <VERSION>9.0.1.0858</VERSION>\n <PIXMAPBANK/>\n <NETWORK>\n"
                              "  <TYPE customModel=\"\" model=\"PC-PT\">Pc</TYPE>\n"
                              "  <NAME translate=\"true\">A &amp; B &lt;1&gt;</NAME>\n </NETWORK>\n</PACKETTRACER5>\n";
        QString error;
        const auto root = parse(in, &error);
        QVERIFY2(root, qPrintable(error));
        QByteArray out = write(*root);
        out.replace("&gt;", ">");
        QByteArray expected = in;
        expected.replace("&gt;", ">");
        QCOMPARE(out, expected);
    }

    void keepsAttributeOrder()
    {
        QString error;
        const auto root = parse("<T b=\"1\" a=\"2\"/>", &error);
        QVERIFY2(root, qPrintable(error));
        QCOMPARE(write(*root), QByteArray("<T b=\"1\" a=\"2\"/>\n"));
    }

    void toleratesControlCharacters()
    {
        const QByteArray in = "<A>\n <LINE>banner motd \x03 hi \x03</LINE>\n</A>\n";
        QString error;
        const auto root = parse(in, &error);
        QVERIFY2(root, qPrintable(error));
        QVERIFY(error.isEmpty());
        QCOMPARE(root->child(u"LINE")->text, QString("banner motd \x03 hi \x03"));
        QCOMPARE(write(*root), in);
    }

    void keepsLeadingSpacesAndBlankText()
    {
        QString error;
        const auto root = parse("<A><LINE> ip address 1.1.1.1 </LINE><LINE> </LINE></A>", &error);
        QVERIFY2(root, qPrintable(error));
        const auto lines = root->all(u"LINE");
        QCOMPARE(lines.size(), size_t(2));
        QCOMPARE(lines[0]->text, QString(" ip address 1.1.1.1 "));
        QCOMPARE(lines[1]->text, QString(" "));
        QCOMPARE(root->textOf(u"LINE"), QString("ip address 1.1.1.1"));
        QCOMPARE(write(*root), QByteArray("<A>\n <LINE> ip address 1.1.1.1 </LINE>\n <LINE> </LINE>\n</A>\n"));
    }

    void reportsMalformedXml()
    {
        QString error;
        QVERIFY(!parse("<A><B></A>", &error));
        QVERIFY(!error.isEmpty());
    }

    void editsAndClones()
    {
        QString error;
        const auto root = parse("<DEVICES><DEVICE><NAME>a</NAME></DEVICE><DEVICE><NAME>b</NAME></DEVICE></DEVICES>", &error);
        QVERIFY2(root, qPrintable(error));
        Element *first = root->all(u"DEVICE")[0];
        QVERIFY(!first->child(u"X"));
        first->setChildText("X", "1");
        QCOMPARE(first->children.back()->name, QString("X"));
        QCOMPARE(first->textOf(u"X"), QString("1"));
        first->setChildText("X", "2");
        QCOMPARE(first->all(u"X").size(), size_t(1));
        QCOMPARE(first->textOf(u"X"), QString("2"));

        first->setAttribute("k", "v");
        first->setAttribute("k", "w");
        QCOMPARE(first->attribute(u"k"), QString("w"));
        QCOMPARE(first->attributes.size(), 1);

        const auto copy = first->clone();
        QVERIFY(copy->parent == nullptr);
        QVERIFY(copy->child(u"X")->parent == copy.get());
        copy->setChildText("X", "changed");
        QCOMPARE(first->textOf(u"X"), QString("2"));
        QVERIFY(copy->child(u"X") != first->child(u"X"));

        Element *second = root->all(u"DEVICE")[1];
        QCOMPARE(second->path(), QString("DEVICES/DEVICE[1]"));
        QCOMPARE(second->child(u"NAME")->path(), QString("DEVICES/DEVICE[1]/NAME"));
        QCOMPARE(root->indexOf(second), 1);
        QCOMPARE(root->find(u"NAME")->text, QString("a"));

        root->remove(first);
        QCOMPARE(root->children.size(), size_t(1));
        QCOMPARE(root->children[0].get(), second);

        root->insert(0, copy->clone());
        QCOMPARE(root->children.size(), size_t(2));
        QVERIFY(root->children[0]->parent == root.get());
        Element &added = root->append("DEVICE");
        QCOMPARE(added.parent, root.get());
    }

    void diffReportsChanges()
    {
        QString error;
        const QByteArray xml = "<R><A><N>old</N><M>1</M></A></R>";
        const auto a = parse(xml, &error);
        const auto b = parse(xml, &error);
        QVERIFY(diff(*a, *b).isEmpty());

        b->find(u"N")->text = "new";
        const QStringList changed = diff(*a, *b);
        QCOMPARE(changed.size(), 1);
        QVERIFY(changed[0].contains("R/A/N"));
        QVERIFY(changed[0].contains("old → new"));

        b->find(u"A")->remove(b->find(u"M"));
        const QStringList removed = diff(*a, *b);
        QCOMPARE(removed.size(), 2);
        QVERIFY(removed[1].contains("removed"));
    }
};

QTEST_APPLESS_MAIN(TestPtxml)
#include "tst_ptxml.moc"
