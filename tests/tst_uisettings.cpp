#include "app/uisettings.h"
#include "core/catalog.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TestUiSettings : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    QString file() const { return dir.filePath("ui.ini"); }
private slots:
    void init() { QFile::remove(file()); }

    void defaultsWhenEmpty()
    {
        QSettings s(file(), QSettings::IniFormat);
        UiSettings ui(&s);
        const QVariantMap expected{{"1", "PC-PT"}, {"2", "2960-24TT"}, {"3", "2911"}, {"4", "3560-24PS"},
                                   {"5", "Server-PT"}, {"6", "Laptop-PT"}, {"7", "AccessPoint-PT"}, {"8", "Hub-PT"}};
        QCOMPARE(ui.shortcuts(), expected);
        QCOMPARE(ui.shortcutFor("2911"), QString("3"));
        for (const QVariant &model : expected)
            QVERIFY2(sim::findModel(model.toString())->inPtLibrary, qPrintable(model.toString())); // all offered
    }
    void assignsAndPersists()
    {
        {
            QSettings s(file(), QSettings::IniFormat);
            UiSettings ui(&s);
            QSignalSpy spy(&ui, &UiSettings::shortcutsChanged);
            QCOMPARE(ui.assignShortcut("r", "1941"), QString());
            QVERIFY(spy.count() >= 1);
            QCOMPARE(ui.shortcutFor("1941"), QString("R"));
            QVERIFY(ui.shortcuts().contains("R"));
        }
        QSettings s(file(), QSettings::IniFormat);
        UiSettings ui(&s);
        QCOMPARE(ui.shortcutFor("1941"), QString("R"));
        QCOMPARE(ui.assignShortcut("Shift+R", "1941"), QString());
        QVERIFY(!ui.shortcuts().contains("R"));
        QCOMPARE(ui.shortcutFor("1941"), QString("Shift+R"));
    }
    void refusesConflicts()
    {
        QSettings s(file(), QSettings::IniFormat);
        UiSettings ui(&s);
        QVERIFY(ui.assignShortcut("3", "1941").contains("2911"));
        QCOMPARE(ui.shortcutFor("2911"), QString("3"));
        QCOMPARE(ui.shortcutFor("1941"), QString());
        for (const QString k : {"V", "H", "C", "B", "T", "N", "O", "S", "Escape", "Delete", "Backspace", "Ctrl+K", "Meta+K"})
            QVERIFY2(ui.assignShortcut(k, "1941").contains("reserved"), qPrintable(k));
        QVERIFY(UiSettings::isReservedKey("v"));
        QVERIFY(!UiSettings::isReservedKey("Shift+V"));
        QVERIFY(!ui.assignShortcut("", "1941").isEmpty());
        QVERIFY(!ui.assignShortcut("A, B", "1941").isEmpty());
        QCOMPARE(ui.shortcutFor("1941"), QString());
    }
    void clearsAndRestores()
    {
        QSettings s(file(), QSettings::IniFormat);
        UiSettings ui(&s);
        ui.clearShortcut("PC-PT");
        QVERIFY(!ui.shortcuts().contains("1"));
        {
            UiSettings again(&s);
            QVERIFY(!again.shortcuts().contains("1"));
        }
        QCOMPARE(ui.assignShortcut("r", "1941"), QString());
        ui.restoreDefaultShortcuts();
        QCOMPARE(ui.shortcuts().size(), 8);
        QCOMPARE(ui.shortcutFor("PC-PT"), QString("1"));
        QCOMPARE(ui.shortcutFor("1941"), QString());
    }
    void dropsUnusableStoredEntries()
    {
        QSettings s(file(), QSettings::IniFormat);
        s.setValue("shortcutsCustomised", true);
        s.beginGroup("shortcuts");
        s.setValue("PC-PT", "V");        // a tool key
        s.setValue("OLD-MODEL", "3");    // a model that no longer exists
        s.setValue("1941", "R");         // two models on one key: only one survives
        s.setValue("2911", "R");
        s.setValue("Hub-PT", "Ctrl+K");  // invalid
        s.setValue("Server-PT", "5");    // fine
        s.endGroup();
        UiSettings ui(&s);
        const QVariantMap m = ui.shortcuts();
        QVERIFY(!m.contains("V"));
        QVERIFY(!m.contains("3"));
        QVERIFY(!m.contains("Ctrl+K"));
        QCOMPARE(m.size(), 2);
        QCOMPARE(m.value("5").toString(), QString("Server-PT"));
        QVERIFY(m.value("R").toString() == "1941" || m.value("R").toString() == "2911");
        // Assigning still works on top of the cleaned map.
        QCOMPARE(ui.assignShortcut("3", "2960-24TT"), QString());
        QCOMPARE(ui.shortcutFor("2960-24TT"), QString("3"));
    }
    void dropsModelsNotOffered()
    {
        QSettings s(file(), QSettings::IniFormat);
        s.setValue("shortcutsCustomised", true);
        s.beginGroup("shortcuts");
        s.setValue("IE-9320-26S2C", "R"); // a model NetSim cannot create in Packet Tracer files
        s.setValue("Server-PT", "5");
        s.endGroup();
        UiSettings ui(&s);
        QCOMPARE(ui.shortcuts(), (QVariantMap{{"5", "Server-PT"}}));
        QVERIFY(!ui.assignShortcut("R", "IE-9320-26S2C").isEmpty());
        QCOMPARE(ui.shortcutFor("IE-9320-26S2C"), QString());
        QVERIFY(!ui.assignShortcut("R", "toaster").isEmpty());
        QCOMPARE(ui.shortcuts(), (QVariantMap{{"5", "Server-PT"}}));
    }
    void remembersPanelState()
    {
        {
            QSettings s(file(), QSettings::IniFormat);
            UiSettings ui(&s);
            QSignalSpy spy(&ui, &UiSettings::configStateChanged);
            ui.setConfigTab("router", "Routing");
            ui.setCardCollapsed("router", "Static routes", true);
            QCOMPARE(spy.count(), 2);
            QCOMPARE(ui.configTab("router"), QString("Routing"));
            QCOMPARE(ui.configTab("switch"), QString());
            QVERIFY(ui.cardCollapsed("router", "Static routes"));
            QVERIFY(!ui.cardCollapsed("l3switch", "Static routes"));
        }
        QSettings s(file(), QSettings::IniFormat);
        UiSettings ui(&s);
        QCOMPARE(ui.configTab("router"), QString("Routing"));
        QVERIFY(ui.cardCollapsed("router", "Static routes"));
    }
    void snapEnabledDefaultsOnAndPersists()
    {
        {
            QSettings s(file(), QSettings::IniFormat);
            UiSettings ui(&s);
            QVERIFY(ui.snapEnabled());
            QSignalSpy spy(&ui, &UiSettings::snapEnabledChanged);
            ui.setSnapEnabled(true); // unchanged: no signal
            QCOMPARE(spy.count(), 0);
            ui.setSnapEnabled(false);
            QCOMPARE(spy.count(), 1);
            QVERIFY(!ui.snapEnabled());
            ui.setSnapEnabled(false);
            QCOMPARE(spy.count(), 1);
        }
        QSettings s(file(), QSettings::IniFormat);
        QCOMPARE(s.value("snapEnabled").toBool(), false);
        UiSettings ui(&s);
        QVERIFY(!ui.snapEnabled());
    }
};

QTEST_GUILESS_MAIN(TestUiSettings)
#include "tst_uisettings.moc"
