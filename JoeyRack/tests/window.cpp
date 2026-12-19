#include "window.h"
#include "sites.h"
#include <QtTest>
#include <QtWidgets>
class UI : public QObject {
    Q_OBJECT
  private slots:
    void integratedPages() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        w.show();
        QTest::qWait(30);
        for (QString page : {"tileFiles", "tileChanges", "tileCablemap", "tileFiles"}) {
            auto b = w.findChild<QPushButton*>(page);
            QVERIFY(b);
            b->click();
            QTest::qWait(15);
            QVERIFY(!w.findChild<QPushButton*>("tileGuests"));
            if (page == "tileFiles") {
                auto code = w.findChild<QLineEdit*>("sharedCode");
                QVERIFY(code);
                QVERIFY(code->isVisible());
                QVERIFY(code->text().isEmpty());
                if (QUrl(Sites::shared).host().endsWith(".invalid"))
                    QVERIFY(!code->isEnabled());
            }
            w.openDevice();
        }
        QCOMPARE(w.findChildren<QLineEdit*>("sharedCode").size(), 1);
    }
    void browseRack() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        auto id = w.inventory.add("pve", "Workshop", "");
        QJsonObject host{{"name", "node"}, {"online", true}, {"cores", 4}, {"uptime", 123456}};
        QJsonObject guest{
            {"name", "library"}, {"state", "running"}, {"id", 201}, {"type", "lxc"}, {"node", "node"}};
        QJsonObject data{{"kind", "pve"},
                         {"at", "2026-12-18T12:00:00Z"},
                         {"nodes", QJsonArray{host}},
                         {"guests", QJsonArray{guest}},
                         {"pools", QJsonArray{}}};
        QVERIFY(w.inventory.capture(id, data));
        w.openDevice();
        w.resize(1056, 928);
        w.show();
        QTest::qWait(25);
        auto bar = w.findChild<QWidget*>("classicBar");
        QVERIFY(bar);
        QCOMPARE(bar->height(), 52);
        auto search = w.findChild<QPushButton*>("searchRack");
        QVERIFY(search);
        search->click();
        auto query = w.findChild<QLineEdit*>("globalSearch");
        QVERIFY(query);
        query->setText("library");
        auto hits = w.findChild<QListWidget*>("results");
        QVERIFY(hits);
        QCOMPARE(hits->count(), 1);
        QTest::keyClick(query, Qt::Key_Escape);
        QVERIFY(!query->isVisible());
        auto list = w.findChild<QPushButton*>("tileGuests");
        QVERIFY(list);
        list->click();
        auto find = w.findChild<QLineEdit*>("findGuest");
        QVERIFY(find);
        auto table = w.findChild<QTableWidget*>("records");
        QVERIFY(table);
        QCOMPARE(table->rowCount(), 1);
        find->setText("not here");
        QCOMPARE(table->rowCount(), 0);
        find->setText("201");
        QCOMPARE(table->rowCount(), 1);
        QTest::keyClick(&w, Qt::Key_Left, Qt::AltModifier);
        QTest::qWait(20);
        auto target = w.findChild<QPushButton*>("deviceRow");
        QVERIFY(target);
        target->click();
        QTest::qWait(30);
        auto storage = w.findChild<QPushButton*>("storage");
        QVERIFY(storage);
        storage->click();
        QCOMPARE(w.findChild<QTableWidget*>("records")->rowCount(), 0);
        for (auto b : w.findChildren<QPushButton*>())
            QVERIFY(b->text() != "Inspect");
        for (auto l : w.findChildren<QLabel*>())
            QVERIFY(l->text() != "Owner workspace");
    }
    void capacityAndNotes() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        auto id = w.inventory.add("pve", "East", "");
        QJsonObject node{{"name", "n1"},
                         {"online", true},
                         {"maxmem", 8589934592.},
                         {"mem", 2147483648.},
                         {"cpu", 10.}};
        QJsonObject data{{"kind", "pve"},
                         {"at", "2026-12-18T13:00:00Z"},
                         {"nodes", QJsonArray{node}},
                         {"guests", QJsonArray{}},
                         {"pools", QJsonArray{}}};
        QVERIFY(w.inventory.capture(id, data));
        w.openDevice();
        w.show();
        QTest::qWait(25);
        auto cap = w.findChild<QPushButton*>("actioncapacity");
        QVERIFY(cap);
        cap->click();
        auto request = w.findChild<QSpinBox*>("memoryRequest");
        QVERIFY(request);
        request->setValue(7);
        auto verdict = w.findChild<QLabel*>("fits");
        QVERIFY(verdict);
        QVERIFY(verdict->text().contains("short"));
        request->setValue(4);
        QVERIFY(verdict->text().contains("left"));
        w.openDevice();
        QTimer::singleShot(50, &w, [&] {
            auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto log = dialog->findChild<QPlainTextEdit*>("log");
            QVERIFY(log);
            log->setPlainText("Replaced a cable");
            dialog->findChild<QPushButton*>("save")->click();
        });
        auto note = w.findChild<QPushButton*>("actionnotes");
        QVERIFY(note);
        note->click();
        QFile f(d.filePath("notes.txt"));
        QVERIFY(f.open(QFile::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("Replaced a cable"));
        QVERIFY(!(f.permissions() & QFile::ReadOther));
    }
    void connection() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        w.show();
        auto check = w.findChild<QPushButton*>("actioncheck");
        QVERIFY(check);
        check->click();
        auto now = w.findChild<QPushButton*>("checkNow");
        QVERIFY(now);
        QVERIFY(now->isEnabled());
        if (qEnvironmentVariableIsSet("JR_CHECK_NETWORK")) {
            now->click();
            QTRY_VERIFY_WITH_TIMEOUT(now->isEnabled(), 13000);
            QStringList states;
            for (auto l : w.findChildren<QLabel*>())
                states << l->text();
            QVERIFY(states.contains(QUrl(Sites::team).host().endsWith(".invalid") ? "Not configured"
                                                                                  : "Reachable"));
            QVERIFY(states.contains("Verified") || states.contains("Not using Mullvad"));
            qInfo() << "Team reachable; Mullvad exit verified?" << states.contains("Verified");
        }
    }
    void inspectSwitchSnapshot() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        auto id = w.inventory.add("ex24", "Fixture switch", "");
        QJsonObject p{{"name", "ge-0/0/1"}, {"poe", "on"}, {"link", "up"}, {"watts", 3.0}};
        QJsonObject data{{"kind", "ex24"},
                         {"at", "2026-12-18T12:00:00Z"},
                         {"draw", 17.5},
                         {"budget", 360.0},
                         {"ports", QJsonArray{p}}};
        QVERIFY(w.inventory.capture(id, data));
        w.show();
        w.openDevice(id);
        QTest::qWait(20);
        auto panel = w.findChild<QWidget*>("panel");
        QVERIFY(panel);
        QTest::keyClick(panel, Qt::Key_Down);
        QStringList labels;
        for (auto l : w.findChildren<QLabel*>())
            labels << l->text();
        QVERIFY(labels.contains("ge-0/0/1"));
        QVERIFY(labels.contains("17.5 W"));
    }
    void portTable() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        auto id = w.inventory.add("ex24", "Cabinet", "");
        QVERIFY(w.inventory.label(id, 5, "Upstairs"));
        w.openDevice();
        w.show();
        QTest::qWait(10);
        auto ports = w.findChild<QPushButton*>("actionports");
        QVERIFY(ports);
        ports->click();
        auto t = w.findChild<QTableWidget*>("portList");
        QVERIFY(t);
        QCOMPARE(t->rowCount(), 24);
        w.findChild<QLineEdit*>("portFilter")->setText("stairs");
        QVERIFY(t->isRowHidden(1));
        QVERIFY(!t->isRowHidden(5));
        QCOMPARE(t->item(5, 1)->text(), QString("ge-0/0/5"));
        t->cellActivated(5, 1);
        QVERIFY(w.findChild<QWidget*>("panel"));
    }
    void addSwitch() {
        QTemporaryDir d;
        Window w(d.filePath("ui.json"));
        w.show();
        QTest::qWait(60);
        auto add = w.findChild<QPushButton*>("add");
        QVERIFY(add);
        QTimer::singleShot(50, &w, [&]() {
            auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto name = dialog->findChild<QLineEdit*>("name");
            QVERIFY(name);
            auto kind = dialog->findChild<QComboBox*>("kind");
            QVERIFY(kind);
            kind->setCurrentIndex(kind->findData("ex48"));
            name->setText("Floor switch");
            dialog->findChild<QPushButton*>("save")->click();
        });
        add->click();
        QTest::qWait(60);
        QCOMPARE(w.inventory.devices.size(), 1);
        QCOMPARE(w.inventory.devices.first()["kind"].toString(), QString("ex48"));
        auto face = w.findChild<QWidget*>("panel");
        QVERIFY(face);
        QVERIFY(face->isVisible());
        QVERIFY(w.findChild<QPushButton*>("editLabel"));
        auto id = w.inventory.devices.first()["id"].toString();
        QVERIFY(w.inventory.label(id, 47, "Office"));
        w.openDevice(id);
        QTest::qWait(10);
        w.resize(980, 680);
        QTest::qWait(20);
        QVERIFY(w.width() <= 980);
        auto path = qEnvironmentVariable("JR_QA");
        if (!path.isEmpty())
            w.grab().save(path + "/switch.png");
    }
};
QTEST_MAIN(UI)
#include "window.moc"
