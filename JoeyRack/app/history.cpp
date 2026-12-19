#include "history.h"
#include "inventory.h"
#include <QDateTime>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPolygon>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
QLabel* text(const QString& value, bool muted = false, bool bold = false) {
    auto label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setStyleSheet(QString("color:%1;font-weight:%2;background:transparent;")
                             .arg(muted ? "#b1b0b4" : "#fafafa", bold ? "600" : "400"));
    label->setText(value);
    return label;
}
QString localTime(const QString& at) {
    return QDateTime::fromString(at, Qt::ISODate).toLocalTime().toString("MMM d, yyyy  HH:mm:ss t");
}
QIcon glyph(bool download) {
    QPixmap pixmap(40, 40);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#85baff"), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (download) {
        p.drawLine(10, 2, 10, 12);
        p.drawPolyline(QPolygon({QPoint(6, 8), QPoint(10, 12), QPoint(14, 8)}));
        p.drawPolyline(QPolygon({QPoint(3, 13), QPoint(3, 17), QPoint(17, 17), QPoint(17, 13)}));
    } else {
        p.drawEllipse(QRectF(2, 2, 16, 16));
        p.drawPolyline(QPolygon({QPoint(10, 5), QPoint(10, 10), QPoint(14, 12)}));
    }
    p.end();
    return QIcon(pixmap);
}
void addEvent(QVBoxLayout* layout, const Inventory::Change& event) {
    layout->addSpacing(6);
    layout->addWidget(text(localTime(event.at), true));
    layout->addWidget(text(event.lines.join("\n")));
}
} // namespace

int healthCount(const Inventory& inventory) {
    int count = 0;
    for (const auto& d : inventory.devices)
        count += Inventory::warnings(d["snapshot"].toObject()).size();
    return count;
}

QWidget* historyPage(Inventory& inventory, std::function<void(QString)> openDevice, QWidget* parent) {
    auto scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto body = new QWidget;
    body->setObjectName("historyBody");
    body->setAttribute(Qt::WA_StyledBackground);
    body->setStyleSheet(R"(
        QWidget#historyBody {background:#222226;}
        QWidget#historyCard {background:#363639;border-radius:12px;}
        QLabel, QPushButton {font-family:'Adwaita Sans';font-size:15px;color:#fafafa;}
        QPushButton {background:#454549;border-radius:8px;border:1px solid transparent;padding:6px 12px;}
        QPushButton:hover {background:#505055;}
        QPushButton:focus {border-color:#85baff;}
    )");
    auto stack = new QVBoxLayout(body);
    stack->setContentsMargins(24, 18, 24, 24);
    stack->setSpacing(12);
    auto header = new QHBoxLayout;
    auto clock = new QLabel;
    clock->setPixmap(glyph(false).pixmap(20, 20));
    header->addWidget(clock);
    const int count = healthCount(inventory);
    header->addWidget(
        text(count == 1 ? QString("1 warning") : QString("%1 warnings").arg(count), false, true), 1);
    auto save = new QPushButton(glyph(true), "Export report");
    save->setEnabled(!inventory.devices.isEmpty());
    header->addWidget(save);
    stack->addLayout(header);
    stack->addWidget(text("Warnings reflect the last saved snapshots, not live status. Reports omit "
                          "names, targets and notes.",
                          true));
    auto status = text({});
    status->hide();
    stack->addWidget(status);
    QObject::connect(save, &QPushButton::clicked, body, [body, status, &inventory] {
        QPointer<QWidget> guard(body);
        const auto path = QFileDialog::getSaveFileName(body, "Export report to a new file",
                                                       "JoeyRack-report.txt", "Text report (*.txt)",
                                                       nullptr, QFileDialog::DontConfirmOverwrite);
        if (!guard || path.isEmpty())
            return;
        status->setText(inventory.exportReport(path)
                            ? "Report saved."
                            : "Could not save. Choose a new file name in a writable folder.");
        status->show();
    });
    if (inventory.devices.isEmpty())
        stack->addWidget(text("Add a device to start tracking changes."));
    for (const auto& device : inventory.devices) {
        const auto id = device["id"].toString();
        auto card = new QWidget;
        card->setObjectName("historyCard");
        card->setAttribute(Qt::WA_StyledBackground);
        auto layout = new QVBoxLayout(card);
        layout->setContentsMargins(16, 14, 16, 16);
        layout->setSpacing(6);
        auto row = new QHBoxLayout;
        row->addWidget(text(device["title"].toString(), false, true), 1);
        auto open = new QPushButton("Open device");
        open->setEnabled(bool(openDevice));
        QObject::connect(open, &QPushButton::clicked, card, [openDevice, id] {
            if (openDevice)
                openDevice(id);
        });
        row->addWidget(open);
        layout->addLayout(row);
        stack->addWidget(card);
        const auto snapshot = device["snapshot"].toObject();
        if (snapshot.isEmpty()) {
            layout->addWidget(
                text("No snapshot yet. Refresh this device to establish a baseline.", true));
            continue;
        }
        layout->addWidget(text("Last snapshot: " + localTime(snapshot["at"].toString()), true));
        const auto warnings = Inventory::warnings(snapshot);
        if (!warnings.isEmpty())
            layout->addWidget(text(warnings.join("\n"), false, true));
        const auto events = Inventory::changes(device);
        if (events.isEmpty()) {
            layout->addWidget(text("No recorded changes.", true));
            continue;
        }
        addEvent(layout, events.first());
        if (events.size() > 1) {
            auto more = new QPushButton("Earlier changes");
            more->setCheckable(true);
            layout->addWidget(more, 0, Qt::AlignLeft);
            auto earlier = new QWidget;
            auto list = new QVBoxLayout(earlier);
            list->setContentsMargins(0, 0, 0, 0);
            for (qsizetype i = 1; i < events.size(); ++i)
                addEvent(list, events.at(i));
            layout->addWidget(earlier);
            earlier->hide();
            QObject::connect(more, &QPushButton::toggled, earlier, [earlier, more](bool show) {
                earlier->setVisible(show);
                more->setText(show ? "Hide earlier changes" : "Earlier changes");
            });
        }
    }
    stack->addStretch();
    scroll->setWidget(body);
    return scroll;
}
