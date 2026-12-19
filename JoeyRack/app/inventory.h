#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

// No access credentials or live data are compiled into the application.
class Inventory {
  public:
    explicit Inventory(QString f) : file(std::move(f)) {}
    const QString file;
    QList<QJsonObject> devices;
    QString error;
    bool load();
    QJsonObject get(const QString& id) const;
    QString add(const QString& kind, QString title, QString host);
    bool edit(const QString& id, QString title, QString host);
    bool label(const QString& id, int port, QString text);
    bool capture(const QString& id, const QJsonObject& snapshot);
    static constexpr int historyLimit = 12;
    struct Change {
        QString at;
        QStringList lines;
    };
    static QList<Change> changes(const QJsonObject& device);
    static QStringList warnings(const QJsonObject& snapshot);
    bool exportReport(const QString& path) const;
    bool remove(const QString& id);
    static bool validHost(const QString&);
    static bool validSnapshot(const QString&, const QJsonObject&);
    static int ports(QString k) { return k == "ex24" ? 24 : k == "ex48" ? 48 : 0; }
    static QStringList kinds() { return {"ex24", "ex48", "opn", "pve"}; }
    static QString type(const QString& k);

  private:
    QByteArray revision;
    bool blocked = false;
    bool write(const QList<QJsonObject>& next);
    bool replace(const QString& id, const QJsonObject& item);
    bool check(const QString& title, const QString& target, const QString& exclude);
};
