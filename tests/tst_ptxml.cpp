#include "core/pktfile.h"
#include "core/ptxml.h"

#include <QtTest>

using namespace sim::ptxml;

// A bound that only catches a diff gone quadratic-in-memory or worse (these take well under a
// second): generous, so a loaded machine never fails them. The inputs still take the LCS path
// and, for the huge list, the in-order fallback.
static constexpr qint64 kTooSlowMs = 60000;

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

    // Text that only survives escaped: a carriage return (a parser turns a raw one into a line
    // feed), "]]>" (not allowed raw), and line breaks or tabs inside attributes.
    void escapesWhatAParserWouldChange()
    {
        QString error;
        const auto root = parse("<A><T>a&#13;\nb ]]&gt; c</T><B v=\"x&#10;y&#9;z&#13;\"/></A>", &error);
        QVERIFY2(root, qPrintable(error));
        QCOMPARE(root->child(u"T")->text, QString("a\r\nb ]]> c"));
        QCOMPARE(root->child(u"B")->attribute(u"v"), QString("x\ny\tz\r"));
        const auto again = parse(write(*root), &error);
        QVERIFY2(again, qPrintable(error));
        QCOMPARE(again->child(u"T")->text, QString("a\r\nb ]]> c"));
        QCOMPARE(again->child(u"B")->attribute(u"v"), QString("x\ny\tz\r"));
        QCOMPARE(diff(*root, *again), QStringList());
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
        QVERIFY(changed[0].contains("\"old\" → \"new\""));
    }

    void removedChildIsOneLine()
    {
        QString error;
        const QByteArray xml = "<R><A><N>old</N><M>1</M></A></R>";
        const auto a = parse(xml, &error);
        const auto b = parse(xml, &error);
        b->find(u"A")->remove(b->find(u"M"));
        const QStringList removed = diff(*a, *b);
        QCOMPARE(removed.size(), 1);
        QVERIFY(removed[0].contains("removed"));
    }

    static QByteArray lines(const QStringList &values)
    {
        QByteArray xml = "<R><CFG>";
        for (const QString &v : values)
            xml += "<LINE>" + v.toUtf8() + "</LINE>";
        return xml + "</CFG></R>";
    }

    void oneRemovedAmongIdenticalSiblingsIsOneLine()
    {
        QString error;
        const auto a = parse(lines({"x", "x", "x", "x"}), &error);
        const auto b = parse(lines({"x", "x", "x"}), &error);
        const QStringList d = diff(*a, *b);
        QCOMPARE(d.size(), 1);
        QVERIFY(d[0].contains("removed"));
    }

    void insertedLineDoesNotCascade()
    {
        QString error;
        const auto a = parse(lines({"a", "b", "c", "d", "e"}), &error);
        const auto b = parse(lines({"a", "b", "NEW", "c", "d", "e"}), &error);
        const QStringList d = diff(*a, *b);
        QCOMPARE(d.size(), 1);
        QVERIFY(d[0].contains("added"));
        const QStringList back = diff(*b, *a);
        QCOMPARE(back.size(), 1);
        QVERIFY(back[0].contains("removed"));
    }

    void changedLineInTheMiddleIsOneChange()
    {
        QString error;
        const auto a = parse(lines({"a", "b", "c"}), &error);
        const auto b = parse(lines({"a", "B", "c"}), &error);
        const QStringList d = diff(*a, *b);
        QCOMPARE(d.size(), 1);
        QVERIFY(d[0].contains("LINE[1]"));
        QVERIFY(d[0].contains("\"b\" → \"B\""));
    }

    void reportsOrderChange()
    {
        QString error;
        const auto a = parse("<R><A>1</A><B>2</B></R>", &error);
        const auto b = parse("<R><B>2</B><A>1</A></R>", &error);
        const QStringList d = diff(*a, *b);
        QCOMPARE(d.size(), 1);
        QVERIFY(d[0].contains("order"));
        const auto c = parse(lines({"a", "b"}), &error);
        const auto e = parse(lines({"b", "a"}), &error);
        const QStringList sameNames = diff(*c, *e);
        QVERIFY(!sameNames.isEmpty());
    }

    void quotesValuesSoSpacesAreVisible()
    {
        QString error;
        const auto a = parse("<R><LINE> ip address 10.0.0.1</LINE></R>", &error);
        const auto b = parse("<R><LINE> ip address 10.0.0.2</LINE></R>", &error);
        const QStringList d = diff(*a, *b);
        QCOMPARE(d.size(), 1);
        QVERIFY2(d[0].contains("text \" ip address 10.0.0.1\" → \" ip address 10.0.0.2\""), qPrintable(d[0]));
    }

    void diffsLargeSiblingListsQuickly()
    {
        QStringList many;
        for (int i = 0; i < 3000; ++i)
            many << QString("line %1").arg(i);
        QStringList fewer = many;
        fewer.removeAt(1500);
        QString error;
        const auto a = parse(lines(many), &error);
        const auto b = parse(lines(fewer), &error);
        QCOMPARE(diff(*a, *b).size(), 1);
    }

    void alignsSeparatedEditsInALongList()
    {
        QStringList many;
        for (int i = 0; i < 3000; ++i)
            many << QString("line %1").arg(i);
        QStringList edited = many;
        edited.insert(10, "inserted");
        edited.removeAt(2501); // index 2500 of the original
        QString error;
        const auto a = parse(lines(many), &error);
        const auto b = parse(lines(edited), &error);
        QElapsedTimer timer;
        timer.start();
        const QStringList d = diff(*a, *b);
        QVERIFY2(timer.elapsed() < kTooSlowMs, "diff too slow");
        QCOMPARE(d.size(), 2);
        QCOMPARE(d.filter("added").size(), 1);
        QCOMPARE(d.filter("removed").size(), 1);
    }

    void alignsLargeFullyDifferentMiddle()
    {
        QStringList many;
        for (int i = 0; i < 1500; ++i)
            many << QString("line %1").arg(i);
        QStringList edited;
        for (int i = 0; i < 1500; ++i)
            edited << (i % 2 ? QString("line %1").arg(i) : QString("other %1").arg(i));
        edited.insert(700, "inserted");
        QString error;
        const auto a = parse(lines(many), &error);
        const auto b = parse(lines(edited), &error);
        QElapsedTimer timer;
        timer.start();
        const QStringList d = diff(*a, *b);
        QVERIFY2(timer.elapsed() < kTooSlowMs, "diff too slow");
        QCOMPARE(d.filter("added").size(), 1);
        QCOMPARE(d.filter("removed").size(), 0);
        QCOMPARE(d.filter("text").size(), 750);
    }

    void fallsBackToInOrderPairingForHugeDifferentLists()
    {
        QStringList first;
        QStringList second;
        for (int i = 0; i < 6000; ++i) {
            first << QString("a %1").arg(i);
            second << QString("b %1").arg(i);
        }
        second.removeLast();
        QString error;
        const auto a = parse(lines(first), &error);
        const auto b = parse(lines(second), &error);
        QElapsedTimer timer;
        timer.start();
        const QStringList d = diff(*a, *b); // 36 million cells: over the table limit
        QVERIFY2(timer.elapsed() < kTooSlowMs, "diff too slow");
        QCOMPARE(d.filter("text").size(), 5999);
        QCOMPARE(d.filter("removed").size(), 1);
    }

    void diffsEncodedFiles()
    {
        const QByteArray x = "<PACKETTRACER5><ENGINE><NAME>R1</NAME></ENGINE></PACKETTRACER5>";
        QString error;
        QVERIFY(sim::ptxml::diffPktFiles(sim::encodePktFile(x), sim::encodePktFile(x), &error).isEmpty());
        QVERIFY(error.isEmpty());
        const QByteArray y = "<PACKETTRACER5><ENGINE><NAME>R2</NAME></ENGINE></PACKETTRACER5>";
        const QString changed = sim::ptxml::diffPktFiles(sim::encodePktFile(x), y, &error);
        QVERIFY(error.isEmpty());
        QVERIFY(changed.contains("ENGINE/NAME"));
    }
};

QTEST_APPLESS_MAIN(TestPtxml)
#include "tst_ptxml.moc"
