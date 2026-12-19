#include "cables.h"
#include "inventory.h"
#include <QtWidgets>
#include <algorithm>

namespace {
struct End {
    QString id, port, node;
    QJsonObject json() const {
        QJsonObject o{{"device", id}, {"port", port}};
        if (!node.isEmpty())
            o.insert("node", node);
        return o;
    }
};
struct Cable {
    End a, b;
};
using Links = QList<Cable>;

QStringList names(const QJsonObject& device, const QString& field) {
    QStringList result;
    for (auto value : device["snapshot"].toObject()[field].toArray())
        result.append(value.toObject()["name"].toString());
    return result;
}
QStringList ports(const QJsonObject& device) {
    int count = Inventory::ports(device["kind"].toString());
    if (!count)
        return names(device, "ports");
    QStringList list;
    for (int i = 0; i < count; ++i)
        list.append("ge-0/0/" + QString::number(i));
    return list;
}
bool clean(const QString& name) {
    static const QRegularExpression forbidden("[\\p{Cc}\\p{Cf}\\p{Zl}\\p{Zp}]");
    return !name.trimmed().isEmpty() && name.size() <= 128 && !name.contains(forbidden);
}
bool exists(const Inventory& inventory, const End& end) {
    auto device = inventory.get(end.id);
    if (device.isEmpty() || !clean(end.port))
        return false;
    if (device["kind"] != "pve")
        return end.node.isEmpty() && ports(device).contains(end.port);
    auto nodes = names(device, "nodes");
    return end.port == end.port.trimmed() &&
           (nodes.isEmpty() ? end.node.isEmpty() : nodes.contains(end.node));
}
// An unscoped port recorded before the first node snapshot still reserves that name.
bool overlaps(const End& a, const End& b) {
    return a.id == b.id && a.port == b.port &&
           (a.node.isEmpty() || b.node.isEmpty() || a.node == b.node);
}
QString problem(const Inventory& inventory, const Links& links, const Cable& cable) {
    if (cable.a.id.isEmpty() || cable.b.id.isEmpty())
        return "Choose a device for each end.";
    if (cable.a.id == cable.b.id && cable.a.node == cable.b.node)
        return "Choose two different devices or nodes.";
    for (auto end : {cable.a, cable.b}) {
        if (!exists(inventory, end)) {
            auto device = inventory.get(end.id);
            if (device["kind"] == "opn" && ports(device).isEmpty())
                return "Open the router and refresh its interfaces first.";
            return "Select a port or enter a node port name (up to 128 characters).";
        }
        for (const auto& link : links)
            if (overlaps(end, link.a) || overlaps(end, link.b))
                return "This port already has a cable. Remove it or choose another port.";
    }
    return {};
}

class Store {
    static constexpr int limit = 4 * 1024 * 1024;
    QString path;
    QByteArray revision;
    bool read(QByteArray& data) const {
        QFileInfo info(path);
        if (info.isSymLink())
            return false;
        if (!info.exists())
            return true;
        QFile file(path);
        if (!info.isFile() || !file.open(QIODevice::ReadOnly))
            return false;
        data = file.read(limit + 1);
        return !data.isEmpty() && data.size() <= limit && file.error() == QFile::NoError;
    }

  public:
    Inventory& inventory;
    Links links;
    explicit Store(Inventory& source)
        : path(QFileInfo(source.file).absoluteDir().filePath("cables.json")), inventory(source) {}
    bool load() {
        if (path == QFileInfo(inventory.file).absoluteFilePath() || !read(revision))
            return false;
        if (revision.isEmpty())
            return true;
        auto db = QJsonDocument::fromJson(revision).object();
        if (db["format"].toInt() != 1 || !db["links"].isArray())
            return false;
        Links next;
        QHash<QString, QSet<QString>> used;
        for (auto value : db["links"].toArray()) {
            Cable link;
            for (auto* end : {&link.a, &link.b}) {
                const auto obj = value.toObject()[end == &link.a ? "a" : "b"].toObject();
                *end = {obj["device"].toString(), obj["port"].toString(), obj["node"].toString()};
                // clean() forbids the separator in either field.
                auto& scopes = used[end->id + QChar(0) + end->port];
                if (!clean(end->id) || !clean(end->port) ||
                    (!end->node.isEmpty() && !clean(end->node)) || obj != end->json() ||
                    scopes.contains(end->node) || scopes.contains(QString()) ||
                    (end->node.isEmpty() && !scopes.isEmpty()))
                    return false;
                scopes.insert(end->node);
            }
            if (link.a.id == link.b.id && link.a.node == link.b.node)
                return false;
            next.append(link);
        }
        links = next;
        return true;
    }
    QString edit(int removeIndex, const Cable& add = {}) {
        const QString failed = "Cannot save cables.json. No changes were made.";
        QLockFile lock(path + ".lock");
        if (!lock.tryLock(100))
            return "Cable map is busy. Try again.";
        QByteArray current;
        if (!read(current) || current != revision)
            return "Cable map changed on disk. Reopen the map before editing.";
        Links next = links;
        QLockFile rackLock(inventory.file + ".lock");
        if (removeIndex < 0) {
            if (!rackLock.tryLock(100))
                return "Inventory is busy. Try again.";
            Inventory disk(inventory.file);
            if (!disk.load() || disk.devices != inventory.devices)
                return "Inventory changed. Reload it before adding cables.";
            auto error = problem(disk, links, add);
            if (!error.isEmpty())
                return error;
            next.append(add);
        } else {
            if (removeIndex >= next.size())
                return failed;
            next.removeAt(removeIndex);
        }
        QJsonArray entries;
        for (const auto& link : next)
            entries.append(QJsonObject{{"a", link.a.json()}, {"b", link.b.json()}});
        auto data =
            QJsonDocument(QJsonObject{{"format", 1}, {"links", entries}}).toJson(QJsonDocument::Compact);
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (data.size() > limit || !file.open(QIODevice::WriteOnly) ||
            !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
            file.write(data) != data.size() || !file.commit())
            return failed;
        revision = data;
        links = next;
        return {};
    }
};

QLabel* caption(const QString& text) {
    auto* label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    label->setStyleSheet("color:#b1b0b4;background:transparent;");
    return label;
}
QComboBox* picker(const QString& name, const QString& description) {
    auto* box = new QComboBox;
    box->setObjectName(name);
    box->setAccessibleName(description);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    box->setMinimumHeight(36);
    return box;
}
class Picker : public QWidget {
    Inventory& rack;
    QComboBox *device, *node, *port;
    void refresh() {
        const auto d = rack.get(device->currentData().toString());
        const bool manual = d["kind"] == "pve";
        node->clear();
        if (manual)
            node->addItems(names(d, "nodes"));
        node->setVisible(node->count() > 0);
        port->clear();
        port->setEditable(manual);
        const auto available = ports(d);
        port->setEnabled(manual || !available.isEmpty());
        if (manual) {
            port->setInsertPolicy(QComboBox::NoInsert);
            port->lineEdit()->setPlaceholderText("Port name, e.g. eno1");
        } else {
            port->setPlaceholderText(d["kind"] == "opn" && available.isEmpty()
                                         ? "Refresh router interfaces"
                                         : "Choose a port");
            port->addItems(available);
            port->setCurrentIndex(-1);
        }
    }

  public:
    Picker(Inventory& inventory, QString side)
        : rack(inventory), device(picker("device" + side, "Device " + side)),
          node(picker("node" + side, "Node " + side)), port(picker("port" + side, "Port " + side)) {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(caption("Endpoint " + side));
        for (auto* box : {device, node, port})
            layout->addWidget(box);
        layout->addStretch();
        device->setPlaceholderText("Choose a device");
        for (auto d : rack.devices)
            device->addItem(d["title"].toString(), d["id"].toString());
        device->setCurrentIndex(-1);
        device->setEnabled(device->count() > 0);
        connect(device, &QComboBox::currentIndexChanged, this, &Picker::refresh);
        refresh();
    }
    End value() const {
        return {device->currentData().toString(),
                port->isEditable() ? port->currentText().trimmed() : port->currentText(),
                node->currentText()};
    }
    void observe(const std::function<void()>& changed) {
        for (auto* box : {device, node, port})
            connect(box, &QComboBox::currentTextChanged, this, changed);
    }
};

// Each branch joins a common vertical trunk to one explicitly recorded peer.
class Wire : public QWidget {
    bool branch, last;

  public:
    Wire(bool trunk, bool finalRow) : branch(trunk), last(finalRow) {
        if (branch)
            setFixedWidth(32);
        else
            setMinimumWidth(42);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#85baff"), 2));
        int y = height() / 2;
        if (branch) {
            p.drawLine(12, 0, 12, last ? y : height());
            p.drawLine(12, y, width(), y);
        } else
            p.drawLine(0, y, width(), y);
        p.setBrush(QColor("#222226"));
        p.drawEllipse(QPoint(branch ? 12 : 5, y), 4, 4);
        if (!branch)
            p.drawEllipse(QPoint(width() - 5, y), 4, 4);
    }
};

class DeviceButton : public QAbstractButton {
    QString title, detail;

  public:
    DeviceButton(QString name, QString description) : title(name), detail(description) {
        setAccessibleName(title + " · " + detail);
        setToolTip((title + "\n" + detail).toHtmlEscaped().prepend("<qt>").append("</qt>"));
        setFixedHeight(62);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(isEnabled() && underMouse() ? "#45454a" : "#363639"));
        p.setPen(hasFocus() ? QPen(QColor("#85baff"), 2) : QPen(Qt::NoPen));
        p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 12, 12);
        p.setPen(QPen(QColor("#85baff"), 2));
        for (int y : {21, 32}) {
            p.drawRoundedRect(QRect(14, y, 20, 8), 2, 2);
            p.drawPoint(19, y + 4);
        }
        auto line = [&](const QString& s, int top, bool heading) {
            QFont f = font();
            f.setBold(heading);
            p.setFont(f);
            p.setPen(QColor(heading ? "#fafafa" : "#b1b0b4"));
            QRect area(46, top, width() - 58, 22);
            p.drawText(area, Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText(s, Qt::ElideMiddle, area.width()));
        };
        line(title, 8, true);
        line(detail, 31, false);
    }
};

class Page : public QWidget {
    Store store;
    std::function<void(QString)> open;
    Picker *a, *b;
    QPushButton* add;
    QLabel *notice, *summary;
    QScrollArea* scroll;
    bool ready;
    Cable selection() const { return {a->value(), b->value()}; }
    void validate() {
        QString reason;
        if (!ready)
            reason = "Cannot read cables.json. Check the file before editing. Nothing was overwritten.";
        else if (store.inventory.devices.isEmpty())
            reason = "Add devices to the rack to start mapping cables.";
        else if (store.inventory.devices.size() == 1 &&
                 names(store.inventory.devices.first(), "nodes").size() < 2)
            reason = "Add a second device to connect a cable.";
        else
            reason = problem(store.inventory, store.links, selection());
        add->setEnabled(reason.isEmpty());
        notice->setText(reason.isEmpty() ? "Saved locally only. Device settings won’t change." : reason);
    }
    void change(int index) {
        const auto error = store.edit(index, selection());
        validate();
        if (!error.isEmpty()) {
            notice->setText(error);
            return;
        }
        draw();
        notice->setText(index < 0 ? "Cable added to this map." : "Cable removed from this map.");
    }
    DeviceButton* card(const QString& id, QString detail = {}) {
        auto d = store.inventory.get(id);
        auto title = d.isEmpty() ? "Missing device · " + id : d["title"].toString();
        if (detail.isEmpty())
            detail = Inventory::type(d["kind"].toString());
        auto* button = new DeviceButton(title, detail);
        button->setObjectName("openCableDevice_" + id);
        button->setEnabled(!d.isEmpty() && bool(open));
        connect(button, &QAbstractButton::clicked, this, [this, id] {
            auto callback = open;
            if (callback)
                callback(id);
        });
        return button;
    }
    QString portLabel(const End& end) const {
        auto label = end.node.isEmpty() ? end.port : end.node + " · " + end.port;
        return exists(store.inventory, end) ? label : "Unavailable · " + label;
    }
    void draw() {
        auto* body = new QWidget;
        body->setObjectName("cableCanvas");
        auto* layout = new QVBoxLayout(body);
        layout->setContentsMargins(0, 0, 8, 8);
        layout->setSpacing(12);
        const auto& links = store.links;
        summary->setText(!ready              ? "Map unavailable"
                         : links.size() == 1 ? "1 manual cable"
                                             : QString::number(links.size()) + " manual cables");
        QHash<QString, int> degree;
        for (const auto& link : links) {
            ++degree[link.a.id];
            ++degree[link.b.id];
        }
        // Keep high-degree devices together; never infer a link from port status.
        QStringList hubs;
        QHash<QString, QList<int>> groups;
        for (int i = 0; i < links.size(); ++i) {
            auto x = links[i].a.id, y = links[i].b.id;
            if (degree[x] < degree[y] || (degree[x] == degree[y] && x > y))
                x = y;
            if (!groups.contains(x))
                hubs.append(x);
            groups[x].append(i);
        }
        for (const auto& hub : hubs) {
            auto* grid = new QGridLayout;
            grid->setSpacing(0);
            grid->setColumnStretch(1, 3);
            grid->setColumnStretch(2, 2);
            grid->setColumnStretch(3, 5);
            grid->addWidget(card(hub), 0, 0, 1, 4);
            int row = 0;
            const auto indices = groups.value(hub);
            for (int i : indices) {
                auto link = links[i];
                if (link.a.id != hub)
                    std::swap(link.a, link.b);
                ++row;
                grid->setRowMinimumHeight(row, 72);
                grid->addWidget(new Wire(true, row == indices.size()), row, 0);
                auto* port = caption(portLabel(link.a));
                port->setTextInteractionFlags(Qt::TextSelectableByMouse);
                port->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                port->setAlignment(Qt::AlignCenter);
                port->setToolTip("<qt>" + port->text().toHtmlEscaped() + "</qt>");
                grid->addWidget(port, row, 1);
                grid->addWidget(new Wire(false, false), row, 2);
                grid->addWidget(card(link.b.id, portLabel(link.b)), row, 3);
                auto* remove = new QPushButton("Remove");
                remove->setObjectName("removeCable");
                remove->setAccessibleName("Remove cable: " + portLabel(link.a) + " to " +
                                          portLabel(link.b));
                remove->setCursor(Qt::PointingHandCursor);
                connect(remove, &QPushButton::clicked, this, [this, i] { change(i); });
                grid->setColumnMinimumWidth(4, 8);
                grid->addWidget(remove, row, 5);
            }
            layout->addLayout(grid);
        }
        int unused = 0;
        auto* grid = new QGridLayout;
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);
        for (auto device : store.inventory.devices) {
            auto id = device["id"].toString();
            if (degree.contains(id))
                continue;
            if (!unused)
                layout->addWidget(caption(
                    !ready ? "Inventory"
                    : links.isEmpty()
                        ? "No cables recorded. Open a device below or choose two endpoints above."
                        : "Devices without cables"));
            grid->addWidget(card(id), unused / 2, unused % 2);
            ++unused;
        }
        layout->addLayout(grid);
        layout->addStretch();
        int position = scroll->verticalScrollBar()->value();
        if (auto* old = scroll->takeWidget()) {
            old->hide();
            old->deleteLater();
        }
        scroll->setWidget(body);
        scroll->verticalScrollBar()->setValue(position);
    }

  public:
    Page(Inventory& inventory, std::function<void(QString)> callback, QWidget* parent)
        : QWidget(parent), store(inventory), open(std::move(callback)), ready(store.load()) {
        setObjectName("cablesPage");
        setAttribute(Qt::WA_StyledBackground);
        setStyleSheet(R"(
            QWidget#cablesPage, QScrollArea, QWidget#cableCanvas {background:#222226;border:none;}
            QWidget {font:15px 'Adwaita Sans';color:#fafafa;}
            QComboBox,QPushButton {background:#363639;border:1px solid transparent;border-radius:12px;padding:7px 10px;}
            QComboBox:focus,QPushButton:focus {border-color:#85baff;}
            QComboBox QAbstractItemView {background:#363639;selection-background-color:#415570;}
            QComboBox QLineEdit {background:transparent;border:none;padding:0px;}
            QPushButton:hover {background:#45454a;}
            QPushButton#addCable:enabled {background:#85baff;color:#192536;font-weight:bold;}
            QPushButton:disabled,QComboBox:disabled {color:#b1b0b4;background:#2d2d31;}
        )");
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 12, 20, 12);
        layout->setSpacing(10);
        auto* controls = new QHBoxLayout;
        a = new Picker(inventory, "A");
        b = new Picker(inventory, "B");
        controls->addWidget(a, 1);
        controls->addWidget(b, 1);
        add = new QPushButton("Add cable");
        add->setObjectName("addCable");
        add->setCursor(Qt::PointingHandCursor);
        controls->addWidget(add, 0, Qt::AlignBottom);
        layout->addLayout(controls);
        notice = caption({});
        layout->addWidget(notice);
        summary = caption({});
        summary->setStyleSheet("font-weight:bold;color:#fafafa;");
        layout->addWidget(summary);
        scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->viewport()->setObjectName("cableCanvas");
        layout->addWidget(scroll, 1);
        connect(add, &QPushButton::clicked, this, [this] { change(-1); });
        for (auto* endpoint : {a, b})
            endpoint->observe([this] { validate(); });
        validate();
        draw();
    }
};
} // namespace

QWidget* cablesPage(Inventory& inventory, std::function<void(QString)> openDevice, QWidget* parent) {
    return new Page(inventory, std::move(openDevice), parent);
}
