#include "cables.h"
#include "inventory.h"
#include <QtTest>
#include <QtWidgets>
#include <memory>

class CablesTest : public QObject {
    Q_OBJECT
  private slots:
    void manualLinks() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Inventory rack(dir.filePath("inventory.json"));
        QVERIFY(rack.load());
        auto sw = rack.add("ex24", "<Core>", {});
        auto node = rack.add("pve", "Node", {});
        auto router = rack.add("opn", "Gateway", {});
        auto big = rack.add("ex48", "Access", {});
        QVERIFY(!sw.isEmpty() && !node.isEmpty() && !big.isEmpty());
        QVERIFY(rack.capture(router,
                             {{"kind", "opn"},
                              {"at", "2026-02-01T12:00:00Z"},
                              {"ports", QJsonArray{QJsonObject{{"name", "igc1"}, {"link", "down"}}}}}));
        QString opened;
        auto make = [&] {
            return std::unique_ptr<QWidget>(cablesPage(rack, [&](QString id) { opened = id; }));
        };
        auto page = make();
        auto* a = page->findChild<QComboBox*>("deviceA");
        auto* b = page->findChild<QComboBox*>("deviceB");
        auto* left = page->findChild<QComboBox*>("portA");
        auto* right = page->findChild<QComboBox*>("portB");
        auto* add = page->findChild<QPushButton*>("addCable");
        QVERIFY(a && b && left && right && add);
        a->setCurrentIndex(a->findData(big));
        QCOMPARE(left->count(), 48);
        QCOMPARE(left->itemText(47), QString("ge-0/0/47"));
        a->setCurrentIndex(a->findData(sw));
        QCOMPARE(left->count(), 24);
        b->setCurrentIndex(b->findData(router));
        QCOMPARE(right->count(), 1);
        QCOMPARE(right->itemText(0), QString("igc1"));
        b->setCurrentIndex(b->findData(node));
        QVERIFY(right->isEditable());
        right->setEditText("eno1");
        left->setCurrentIndex(23);
        QVERIFY(add->isEnabled());
        QFile file(dir.filePath("cables.json"));
        QVERIFY(!file.exists());
        add->click();
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto bytes = file.readAll();
        QVERIFY(bytes.contains("ge-0/0/23") && bytes.contains("eno1"));
        QVERIFY(!bytes.contains("Core"));
#ifdef Q_OS_UNIX
        QVERIFY(!(file.permissions() &
                  (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
#endif
        file.close();
        left->setCurrentIndex(0);
        right->setEditText(" eno1 ");
        QVERIFY(!add->isEnabled());
        right->setEditText("eno2");
        left->setCurrentIndex(left->findText("ge-0/0/23"));
        QVERIFY(!add->isEnabled());
        page = make();
        auto* device = page->findChild<QAbstractButton*>("openCableDevice_" + sw);
        QVERIFY(device);
        device->click();
        QCOMPARE(opened, sw);
        auto* remove = page->findChild<QPushButton*>("removeCable");
        QVERIFY(remove);
        remove->click();
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object()["links"].toArray().size(), 0);
    }
    void removedEndpointCannotBeSaved() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Inventory rack(dir.filePath("inventory.json"));
        QVERIFY(rack.load());
        QVERIFY(!rack.add("ex24", "Core", {}).isEmpty());
        auto peer = rack.add("ex48", "Peer", {});
        QVERIFY(!peer.isEmpty());
        std::unique_ptr<QWidget> page(cablesPage(rack, {}));
        for (QString name : QStringList{"deviceA", "deviceB", "portA", "portB"}) {
            auto* box = page->findChild<QComboBox*>(name);
            QVERIFY(box);
            box->setCurrentIndex(name == "deviceB" ? 1 : 0);
        }
        auto* add = page->findChild<QPushButton*>("addCable");
        QVERIFY(add && add->isEnabled());
        Inventory other(rack.file);
        QVERIFY(other.load());
        QVERIFY(other.remove(peer));
        add->click();
        QVERIFY(!QFile::exists(dir.filePath("cables.json")));
    }
    void corruptDataIsPreserved() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Inventory rack(dir.filePath("inventory.json"));
        QVERIFY(rack.load());
        QVERIFY(!rack.add("ex24", "One", {}).isEmpty());
        QVERIFY(!rack.add("ex48", "Two", {}).isEmpty());
        QFile file(dir.filePath("cables.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("broken"), 6);
        file.close();
        std::unique_ptr<QWidget> page(cablesPage(rack, {}));
        auto* add = page->findChild<QPushButton*>("addCable");
        QVERIFY(add && !add->isEnabled());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("broken"));
    }
};
QTEST_MAIN(CablesTest)
#include "cables_test.moc"
