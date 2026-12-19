#include "inventory.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

static QByteArray hash(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}
static bool clean(const QString& s, int max = 60) {
    return !s.isEmpty() && s.size() <= max && !s.contains(QRegularExpression("[\\p{Cc}\\p{Cf}]"));
}
QString Inventory::type(const QString& k) {
    if (k == "ex24")
        return "EX3400-24P";
    if (k == "ex48")
        return "EX3400-48P";
    if (k == "opn")
        return "OPNsense";
    if (k == "pve")
        return "Proxmox VE";
    return "Unknown";
}
bool Inventory::validHost(const QString& s) {
    static const QRegularExpression valid("\\A[a-zA-Z0-9][a-zA-Z0-9._-]{0,252}\\z");
    return s.isEmpty() || (valid.match(s).hasMatch() && !s.contains(".."));
}
bool Inventory::validSnapshot(const QString& kind, const QJsonObject& s) {
    if (s.isEmpty() || s["kind"] != kind ||
        !QDateTime::fromString(s["at"].toString(), Qt::ISODate).isValid())
        return false;
    if (kind == "pve") {
        if (!s["guests"].isArray() || !s["pools"].isArray() || s["nodes"].toArray().isEmpty())
            return false;
        if (s["nodes"].toArray().size() > 512 || s["guests"].toArray().size() > 10000 ||
            s["pools"].toArray().size() > 1024)
            return false;
        QSet<QString> seen;
        for (auto e : s["nodes"].toArray()) {
            auto o = e.toObject();
            auto n = o["name"].toString();
            if (!clean(n, 128) || seen.contains(n) || !(o["online"].isBool() || o["online"].isNull()))
                return false;
            seen.insert(n);
        }
        for (auto e : s["guests"].toArray())
            if (!e.isObject() || !e.toObject()["id"].isDouble())
                return false;
        return true;
    }
    if (!kinds().contains(kind) || s["ports"].toArray().isEmpty() || s["ports"].toArray().size() > 256)
        return false;
    QSet<QString> seen;
    for (auto e : s["ports"].toArray()) {
        auto o = e.toObject();
        auto n = o["name"].toString();
        if (!clean(n, 128) || seen.contains(n) ||
            !QStringList{"up", "down", "unknown"}.contains(o["link"].toString()))
            return false;
        if (ports(kind)) {
            bool ok = false;
            int p = n.mid(7).toInt(&ok);
            if (!ok || n != "ge-0/0/" + QString::number(p) || p < 0 || p >= ports(kind))
                return false;
        }
        seen.insert(n);
    }
    return true;
}
bool Inventory::load() {
    devices.clear();
    blocked = true;
    revision.clear();
    error.clear();
    QFile f(file);
    if (!f.exists()) {
        blocked = false;
        return true;
    }
    error = "Cannot open this inventory. The original was not changed.";
    if (!f.open(QIODevice::ReadOnly) || f.size() > 32 * 1024 * 1024)
        return false;
    auto bytes = f.readAll();
    auto db = QJsonDocument::fromJson(bytes).object();
    if (db["format"].toInt() != 1 || !db["devices"].isArray())
        return false;
    QList<QJsonObject> next;
    QSet<QString> seen;
    for (auto v : db["devices"].toArray()) {
        const auto d = v.toObject();
        auto id = d["id"].toString(), k = d["kind"].toString();
        if (QUuid(id).isNull() || seen.contains(id) || !kinds().contains(k) ||
            !clean(d["title"].toString()) || !validHost(d["host"].toString()))
            return false;
        if (d.contains("snapshot") && !validSnapshot(k, d["snapshot"].toObject()))
            return false;
        const auto history = d["history"].toArray();
        if ((d.contains("history") && !d["history"].isArray()) || history.size() > historyLimit ||
            (!history.isEmpty() && !d.contains("snapshot")))
            return false;
        for (const auto& prior : history)
            if (!validSnapshot(k, prior.toObject()))
                return false;
        next.append(d);
        seen.insert(id);
    }
    devices = next;
    revision = hash(bytes);
    blocked = false;
    error.clear();
    return true;
}
bool Inventory::write(const QList<QJsonObject>& next) {
    if (blocked)
        return false;
    error = "Unable to save the owner inventory.";
    QDir dir = QFileInfo(file).absoluteDir();
    if (!dir.exists() && !dir.mkpath("."))
        return false;
    QLockFile lock(file + ".lock");
    if (!lock.tryLock(100))
        return false;
    QFile previous(file);
    if (previous.exists()) {
        if (!previous.open(QIODevice::ReadOnly) || previous.size() > 32 * 1024 * 1024 ||
            revision != hash(previous.readAll())) {
            error = "Inventory changed on disk. Reload before editing.";
            return false;
        }
        previous.close();
    } else if (!revision.isEmpty())
        return false;
    QJsonArray items;
    for (auto d : next)
        items.append(d);
    auto bytes =
        QJsonDocument(QJsonObject{{"format", 1}, {"devices", items}}).toJson(QJsonDocument::Compact);
    QSaveFile out(file);
    if (bytes.size() > 32 * 1024 * 1024 || !out.open(QIODevice::WriteOnly))
        return false;
    if (!out.setPermissions(QFile::ReadOwner | QFile::WriteOwner) || out.write(bytes) != bytes.size() ||
        !out.commit())
        return false;
    devices = next;
    revision = hash(bytes);
    error.clear();
    return true;
}
QJsonObject Inventory::get(const QString& id) const {
    for (auto d : devices)
        if (d["id"] == id)
            return d;
    return {};
}
bool Inventory::check(const QString& title, const QString& target, const QString& exclude) {
    if (!clean(title)) {
        error = "Enter a short device name.";
        return false;
    }
    if (!validHost(target)) {
        error = "Use an SSH alias or hostname, not a URL or credentials.";
        return false;
    }
    for (auto d : devices)
        if (d["id"] != exclude &&
            (d["title"].toString().compare(title, Qt::CaseInsensitive) == 0 ||
             (!target.isEmpty() && d["host"].toString().compare(target, Qt::CaseInsensitive) == 0))) {
            error = "This name or target is already in the rack.";
            return false;
        }
    return true;
}
QString Inventory::add(const QString& kind, QString title, QString host) {
    title = title.trimmed();
    host = host.trimmed();
    if (!kinds().contains(kind) || !check(title, host, {}))
        return {};
    auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto next = devices;
    next.append(QJsonObject{{"kind", kind}, {"title", title}, {"id", id}, {"host", host}});
    return write(next) ? id : QString();
}
bool Inventory::replace(const QString& id, const QJsonObject& item) {
    auto next = devices;
    for (int i = 0; i < next.size(); i++)
        if (next[i]["id"] == id) {
            if (item.isEmpty())
                next.removeAt(i);
            else
                next[i] = item;
            return write(next);
        }
    return false;
}
bool Inventory::remove(const QString& id) {
    return replace(id, {});
}
bool Inventory::edit(const QString& id, QString title, QString host) {
    title = title.trimmed();
    host = host.trimmed();
    if (!check(title, host, id))
        return false;
    auto d = get(id);
    if (d["host"] != host) {
        d.remove("snapshot");
        d.remove("history");
        d.remove("stateSince");
    }
    d["title"] = title;
    d["host"] = host;
    return replace(id, d);
}
bool Inventory::label(const QString& id, int p, QString text) {
    auto d = get(id);
    text = text.trimmed();
    if (p < 0 || p >= ports(d["kind"].toString()) || (!text.isEmpty() && !clean(text, 48)))
        return false;
    auto notes = d["notes"].toObject();
    auto key = QString::number(p);
    if (text.isEmpty())
        notes.remove(key);
    else
        notes[key] = text;
    d["notes"] = notes;
    return replace(id, d);
}
namespace {
// Compare the same discrete readings we display. Never treat missing telemetry as down.
struct Reading {
    QString label, state, warning;
};
using Readings = QMap<QString, Reading>;
using Aliases = QMap<QString, QString>;
QString known(const QJsonValue& value, const QStringList& allowed) {
    return allowed.contains(value.toString()) ? value.toString() : QString("unknown");
}
Readings readings(const QJsonObject& s, Aliases* aliases = nullptr) {
    Readings result;
    auto add = [&](QString category, QString identity, QString state, QString warning = {}) {
        const auto key = category + ":" + identity;
        QString label = category;
        if (!identity.isEmpty()) {
            if (aliases && category != "Guest") {
                if (!aliases->contains(key))
                    aliases->insert(key, QString::number(aliases->size() + 1));
                label += " #" + aliases->value(key);
            } else {
                label += " " + identity.replace(QChar(0x1f), " / ");
            }
        }
        result.insert(key, Reading{label, state, warning});
    };
    if (s["kind"] == "pve") {
        const auto q = s["quorate"];
        add("Cluster", {},
            !q.isBool()  ? "unknown"
            : q.toBool() ? "quorate"
                         : "not quorate",
            q.isBool() && !q.toBool() ? "not quorate" : "");
        for (const auto& item : s["nodes"].toArray()) {
            const auto n = item.toObject();
            const auto online = n["online"];
            add("Node", n["name"].toString(),
                !online.isBool()  ? "unknown"
                : online.toBool() ? "online"
                                  : "offline",
                online.isBool() && !online.toBool() ? "offline" : "");
        }
        for (const auto& item : s["guests"].toArray()) {
            const auto g = item.toObject();
            const auto id = g["id"].toInteger();
            if (id > 0)
                add("Guest", QString::number(id),
                    known(g["state"], {"running", "stopped", "paused", "suspended"}));
        }
        for (const auto& item : s["pools"].toArray()) {
            const auto p = item.toObject();
            const auto name = p["name"].toString(), node = p["node"].toString();
            if (!clean(name, 128) || (!node.isEmpty() && !clean(node, 128)))
                continue;
            const double total = p["total"].toDouble(), used = p["used"].toDouble(-1);
            const bool valid = total > 0 && used >= 0;
            const bool full = valid && used / total >= 0.85;
            add("Pool", node.isEmpty() ? name : node + QChar(0x1f) + name,
                !valid ? "unknown"
                : full ? "at least 85% used"
                       : "below 85% used",
                full ? QString::number(100 * (used / total), 'f', 1) + "% used" : QString());
        }
    } else {
        for (const auto& item : s["ports"].toArray()) {
            const auto p = item.toObject();
            const auto name = p["name"].toString();
            add("Link", name, known(p["link"], {"up", "down"}));
            if (Inventory::ports(s["kind"].toString()))
                add("PoE", name, known(p["poe"], {"on", "off", "disabled", "fault"}),
                    p["poe"] == "fault" ? "fault" : "");
        }
    }
    return result;
}
QStringList issues(const Readings& values) {
    QStringList lines;
    for (const auto& v : values)
        if (!v.warning.isEmpty())
            lines << v.label + ": " + v.warning;
    return lines;
}
QStringList difference(const Readings& before, const Readings& after) {
    QStringList lines;
    for (auto it = after.cbegin(); it != after.cend(); ++it) {
        const auto old = before.constFind(it.key());
        const bool guest = it.key().startsWith("Guest:");
        if (old == before.cend()) {
            lines << it->label + (guest ? " added: " : " first reported: ") + it->state;
        } else if (old->state != it->state) {
            if (guest && old->state == "stopped" && it->state == "running")
                lines << it->label + " started";
            else if (guest && old->state == "running" && it->state == "stopped")
                lines << it->label + " stopped";
            else
                lines << it->label + ": " + old->state + " → " + it->state;
        }
    }
    for (auto it = before.cbegin(); it != before.cend(); ++it)
        if (!after.contains(it.key()))
            lines << it->label + (it.key().startsWith("Guest:") ? " disappeared from snapshot"
                                                                : " no longer reported");
    return lines;
}
QString since(const QJsonObject& record, const QJsonObject& snapshot) {
    const auto time = record["stateSince"].toString();
    return QDateTime::fromString(time, Qt::ISODate).isValid() ? time : snapshot["at"].toString();
}
QList<Inventory::Change> timeline(const QJsonObject& device, Aliases* aliases = nullptr) {
    QList<Inventory::Change> events;
    const auto history = device["history"].toArray();
    if (history.isEmpty())
        return events;
    const auto current = device["snapshot"].toObject();
    auto at = since(device, current);
    auto newer = readings(current, aliases);
    for (qsizetype i = history.size(); i > 0; --i) {
        const auto prior = history.at(i - 1).toObject();
        auto older = readings(prior, aliases);
        const auto lines = difference(older, newer);
        if (!lines.isEmpty())
            events.append(Inventory::Change{at, lines});
        at = since(prior, prior);
        newer = std::move(older);
    }
    return events;
}
} // namespace
QStringList Inventory::warnings(const QJsonObject& snapshot) {
    return issues(readings(snapshot));
}
QList<Inventory::Change> Inventory::changes(const QJsonObject& device) {
    return timeline(device);
}

bool Inventory::exportReport(const QString& path) const {
    // Create only: even hard links and aliases of the inventory cannot be overwritten.
    if (path.isEmpty() || QFileInfo(path).absoluteFilePath() == QFileInfo(file).absoluteFilePath())
        return false;
    auto iso = [](const QString& at) {
        return QDateTime::fromString(at, Qt::ISODate).toUTC().toString(Qt::ISODate);
    };
    QString report =
        "JoeyRack owner report • " + QDateTime::currentDateTimeUtc().toString(Qt::ISODate) +
        "\nDevice numbers follow inventory order. Resource numbers are local to each device.\n";
    int number = 0;
    for (const auto& d : devices) {
        report += "\nDevice " + QString::number(++number) + " • " + type(d["kind"].toString()) + "\n";
        const auto s = d["snapshot"].toObject();
        if (s.isEmpty()) {
            report += "No snapshot\n";
            continue;
        }
        Aliases aliases;
        report += "Last snapshot: " + iso(s["at"].toString()) + "\n";
        const auto values = readings(s, &aliases);
        for (const auto& v : values)
            report += v.label + ": " + (v.warning.isEmpty() ? v.state : v.warning) + "\n";
        for (const auto& event : timeline(d, &aliases))
            report += iso(event.at) + "\n  " + event.lines.join("\n  ") + "\n";
    }
    const auto bytes = report.toUtf8();
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner))
        return false;
    if (out.write(bytes) != bytes.size() || !out.flush()) {
        out.remove();
        return false;
    }
    return true;
}
bool Inventory::capture(const QString& id, const QJsonObject& s) {
    auto d = get(id);
    if (!validSnapshot(d["kind"].toString(), s)) {
        error = "The snapshot is invalid or belongs to a different device type.";
        return false;
    }
    auto previous = d["snapshot"].toObject();
    if (!previous.isEmpty() && !difference(readings(previous), readings(s)).isEmpty()) {
        auto history = d["history"].toArray();
        // Keep the first observation of each transition, even after identical refreshes.
        const auto observed = since(d, previous);
        if (observed != previous["at"].toString())
            previous["stateSince"] = observed;
        else
            previous.remove("stateSince");
        history.append(previous);
        while (history.size() > historyLimit)
            history.removeFirst();
        d["history"] = history;
        d["stateSince"] = s["at"];
    }
    d["snapshot"] = s;
    return replace(id, d);
}
