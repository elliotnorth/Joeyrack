#include "inventory.h"
#include <QJsonDocument>
#include <QtTest>
class Checks : public QObject {
    Q_OBJECT
  private slots:
    void persist() {
        QTemporaryDir temp;
        Inventory inv(temp.filePath("rack.json"));
        QVERIFY(inv.load());
        QCOMPARE(inv.devices.size(), 0);
        QString id = inv.add("ex48", "Core", "lab-sw");
        QVERIFY(!id.isEmpty());
        QVERIFY(inv.add("ex24", "Edge", "LAB-SW").isEmpty());
        QVERIFY(inv.add("opn", "Gateway", "-oFoo").isEmpty());
        QVERIFY(inv.add("unknown", "x", "other").isEmpty());
        QVERIFY(inv.add("pve", "Node", "https://name:pass@host").isEmpty());
        QVERIFY(inv.add("ex24", "Core", "").isEmpty());
        QVERIFY(!inv.add("opn", "Router", "").isEmpty());
        QVERIFY(inv.label(id, 47, "Studio uplink"));
        QVERIFY(!inv.label(id, 48, "Invalid"));
        Inventory after(inv.file);
        QVERIFY(after.load());
        QCOMPARE(after.devices.size(), 2);
        QCOMPARE(after.get(id).value("notes").toObject().value("47").toString(),
                 QString("Studio uplink"));
        QVERIFY(after.remove(id));
        QVERIFY(!after.remove(id));
        QVERIFY(inv.load());
        QCOMPARE(inv.devices.size(), 1);
    }
    void snapshots() {
        QTemporaryDir temp;
        Inventory inv(temp.filePath("rack.json"));
        QString id = inv.add("pve", "Compute", "");
        QJsonObject node{{"name", "alpha"}, {"online", true}};
        QJsonObject s{
            {"kind", "pve"},          {"at", "2026-12-18T22:00:00Z"}, {"nodes", QJsonArray{node}},
            {"guests", QJsonArray{}}, {"pools", QJsonArray{}},        {"cluster", "West"},
            {"quorate", false}};
        QVERIFY(inv.capture(id, s));
        QCOMPARE(inv.get(id)["snapshot"].toObject()["quorate"].toBool(true), false);
        s["kind"] = "opn";
        QVERIFY(!inv.capture(id, s));
        s["kind"] = "pve";
        s["nodes"] = QJsonArray{};
        QVERIFY(!inv.capture(id, s));
        QCOMPARE(inv.get(id)["snapshot"].toObject()["nodes"].toArray().size(), 1);
        QVERIFY(inv.edit(id, "Rack", "newhost"));
        QVERIFY(inv.get(id)["snapshot"].toObject().isEmpty());
    }
    void changes() {
        QTemporaryDir dir;
        Inventory inv(dir.filePath("rack.json"));
        auto id = inv.add("pve", "Compute", "private-target");
        QJsonObject node{{"name", "private-target"}, {"online", true}};
        QJsonObject guest{{"id", 101}, {"state", "stopped"}, {"name", "secret"}};
        QJsonObject pool{{"name", "data"}, {"node", "private-target"}, {"used", 84}, {"total", 100}};
        QJsonObject s{{"kind", "pve"},
                      {"at", "2026-12-18T10:00:00Z"},
                      {"nodes", QJsonArray{node}},
                      {"guests", QJsonArray{guest}},
                      {"pools", QJsonArray{pool}}};
        QVERIFY(inv.capture(id, s));
        QVERIFY(inv.load());
        QVERIFY(Inventory::changes(inv.get(id)).isEmpty());
        QVERIFY(Inventory::warnings(s).isEmpty());
        node["cpu"] = 0.7;
        s["nodes"] = QJsonArray{node};
        s["at"] = "2026-12-18T11:00:00Z";
        QVERIFY(inv.capture(id, s));
        QVERIFY(inv.get(id)["history"].toArray().isEmpty());
        guest["state"] = "running";
        node["online"] = false;
        pool["used"] = 85;
        s["quorate"] = false;
        s["nodes"] = QJsonArray{node};
        s["guests"] = QJsonArray{guest};
        s["pools"] = QJsonArray{pool};
        s["at"] = "2026-12-18T12:00:00Z";
        QVERIFY(inv.capture(id, s));
        QCOMPARE(Inventory::warnings(s).size(), 3);
        s["at"] = "2026-12-18T13:00:00Z";
        QVERIFY(inv.capture(id, s));
        QVERIFY(inv.load());
        QCOMPARE(inv.get(id)["history"].toArray().size(), 1);
        auto events = Inventory::changes(inv.get(id));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().at, QString("2026-12-18T12:00:00Z"));
        QVERIFY(events.first().lines.join(" ").contains("101 started"));
        guest["state"] = "stopped";
        s["guests"] = QJsonArray{guest};
        QVERIFY(inv.capture(id, s));
        QVERIFY(Inventory::changes(inv.get(id)).first().lines.join(" ").contains("101 stopped"));
        s["guests"] = QJsonArray{};
        QVERIFY(inv.capture(id, s));
        QVERIFY(Inventory::changes(inv.get(id)).first().lines.join(" ").contains("101 disappeared"));
        guest["state"] = "stopped";
        s["guests"] = QJsonArray{guest};
        QVERIFY(inv.capture(id, s));
        QVERIFY(Inventory::changes(inv.get(id)).first().lines.join(" ").contains("101 added"));
        QVERIFY(!inv.exportReport(inv.file));
        QFile report(dir.filePath("report.txt"));
        QVERIFY(inv.exportReport(report.fileName()));
        QVERIFY(!inv.exportReport(report.fileName()));
        QVERIFY(report.open(QIODevice::ReadOnly));
        auto text = report.readAll();
        QVERIFY(text.contains("101 started"));
        QVERIFY(!text.contains("private-target"));
        QVERIFY(!text.contains("secret"));
        QVERIFY(inv.load());
        QVERIFY(inv.edit(id, "Other", "newhost"));
        QVERIFY(!inv.get(id).contains("history"));
        QVERIFY(Inventory::changes(inv.get(id)).isEmpty());
    }
    void missingReadings() {
        QJsonObject node{{"name", "alpha"}, {"online", QJsonValue::Null}};
        QJsonObject pool{{"name", "data"}, {"used", 90}};
        QJsonObject s{
            {"kind", "pve"},          {"at", "2026-12-18T10:00:00Z"}, {"nodes", QJsonArray{node}},
            {"guests", QJsonArray{}}, {"pools", QJsonArray{pool}},    {"quorate", QJsonValue::Null}};
        QVERIFY(Inventory::warnings(s).isEmpty());
        QTemporaryDir dir;
        Inventory inv(dir.filePath("rack.json"));
        auto id = inv.add("pve", "Compute", "");
        QVERIFY(inv.capture(id, s));
        auto device = inv.get(id);
        device["history"] = QJsonArray{QJsonObject{{"kind", "opn"}}};
        QFile f(inv.file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        auto bytes = QJsonDocument(QJsonObject{{"format", 1}, {"devices", QJsonArray{device}}}).toJson();
        QCOMPARE(f.write(bytes), bytes.size());
        f.close();
        QVERIFY(!inv.load());
        QVERIFY(!inv.capture(id, s));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), bytes);
    }
    void links() {
        QTemporaryDir dir;
        Inventory inv(dir.filePath("rack.json"));
        auto id = inv.add("ex24", "Switch", "");
        QJsonObject port{{"name", "ge-0/0/0"}, {"link", "unknown"}, {"poe", "fault"}};
        QJsonObject s{{"kind", "ex24"}, {"at", "2026-12-18T10:00:00Z"}, {"ports", QJsonArray{port}}};
        QVERIFY(inv.capture(id, s));
        QCOMPARE(Inventory::warnings(s).size(), 1);
        for (int i = 0; i < Inventory::historyLimit + 3; ++i) {
            port["link"] = i % 2 ? "up" : "down";
            s["ports"] = QJsonArray{port};
            QVERIFY(inv.capture(id, s));
        }
        QVERIFY(inv.load());
        auto before = inv.get(id);
        QCOMPARE(before["history"].toArray().size(), Inventory::historyLimit);
        QVERIFY(Inventory::changes(before).first().lines.join(" ").contains("ge-0/0/0"));
        s["ports"] = QJsonArray{};
        QVERIFY(!inv.capture(id, s));
        QCOMPARE(inv.get(id), before);
    }
    void protect() {
        QTemporaryDir d;
        Inventory i(d.filePath("a.json"));
        QFile f(i.file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{}broken");
        f.close();
        QVERIFY(!i.load());
        QVERIFY(i.add("ex24", "Bad", "").isEmpty());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("{}broken"));
    }
};
QTEST_GUILESS_MAIN(Checks)
#include "model.moc"
