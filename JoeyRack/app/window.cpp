#include "window.h"
#include "cables.h"
#include "history.h"
#include "sharedfiles.h"
#include "sites.h"
#include <QtNetwork>
#include <QtWidgets>
#include <cmath>

using Obj = QJsonObject;
namespace {
const QString fg = "#fafafa", muted = "#b1b0b4", accent = "#f3b374", mint = "#8bd9ac", blue = "#85baff",
              line = "#4b4b52", red = "#ff9693";
bool configured(const char* site) {
    const QUrl url(QString::fromLatin1(site));
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() &&
           !url.host().endsWith(".invalid") && url.userInfo().isEmpty() && url.path().isEmpty() &&
           !url.hasQuery() && !url.hasFragment();
}
QString text(Obj d, QString k) {
    return d[k].toString();
}
QString safe(QString s, int n = 32) {
    return s.size() > n ? s.left(n - 1) + "…" : s;
}
QString date(Obj d) {
    auto t = QDateTime::fromString(text(d, "at"), Qt::ISODate);
    return t.isValid() ? t.toLocalTime().toString("MMM d, h:mm AP") : "No snapshot";
}
QString dataSize(double b) {
    if (b <= 0)
        return "—";
    return QString::number(b / 1073741824., 'f', 1) + " GiB";
}
QString pct(double value) {
    return QString::number(value, 'f', 1) + "%";
}
int count(QJsonArray a, QString k, QString value) {
    int n = 0;
    for (auto v : a)
        if (v.toObject()[k] == value)
            n++;
    return n;
}
QFont fontFor(int px, bool bold = false, bool mono = false) {
    QFont f = mono ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QApplication::font();
    f.setPixelSize(px);
    f.setWeight(bold ? QFont::Bold : QFont::Normal);
    return f;
}
QLabel* label(QString s, int px = 14, QString color = fg, bool bold = false, bool mono = false) {
    auto* l = new QLabel(s);
    l->setTextFormat(Qt::PlainText);
    l->setFont(fontFor(px, bold, mono));
    l->setStyleSheet("color:" + color + ";background:transparent;");
    return l;
}
QPushButton* button(QString title, QString name = {}) {
    auto* b = new QPushButton(title);
    b->setObjectName(name);
    b->setCursor(Qt::PointingHandCursor);
    b->setMinimumHeight(34);
    return b;
}
QHBoxLayout* row(QWidget* parent = nullptr, int x = 0, int y = 0) {
    auto* l = new QHBoxLayout(parent);
    l->setContentsMargins(x, y, x, y);
    l->setSpacing(12);
    return l;
}
QVBoxLayout* col(QWidget* parent = nullptr, int x = 0, int y = 0) {
    auto* l = new QVBoxLayout(parent);
    l->setContentsMargins(x, y, x, y);
    l->setSpacing(8);
    return l;
}
void clear(QLayout* l) {
    while (auto i = l->takeAt(0)) {
        if (auto w = i->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        } else if (i->layout())
            clear(i->layout());
        delete i;
    }
}
void meter(QVBoxLayout* l, double fraction, QString c) {
    auto* p = new QProgressBar;
    p->setRange(0, 1000);
    p->setValue(qRound(qBound(0., fraction, 1.) * 1000));
    p->setTextVisible(false);
    p->setFixedHeight(5);
    p->setStyleSheet(
        "QProgressBar{background:#424248;border-radius:3px;} QProgressBar::chunk{background:" + c +
        ";border-radius:3px;}");
    l->addWidget(p);
}
QString linkState(Obj p) {
    QString status = text(p, "link");
    return status == "up" ? "Up" : status == "down" ? "Down" : "Unknown";
}
QColor linkColor(Obj p) {
    return text(p, "link") == "up"     ? QColor(mint)
           : text(p, "link") == "down" ? QColor("#576264")
                                       : QColor("#3c4446");
}
Obj port(QJsonArray list, int p) {
    for (auto v : list)
        if (v.toObject()["name"] == "ge-0/0/" + QString::number(p))
            return v.toObject();
    return {};
}
// Painted faceplates make unknown, down, powered and active independent states.
class Panel : public QWidget {
  public:
    int n = 0, selection = 0;
    QJsonArray rows;
    Obj notes;
    std::function<void(int)> choose;
    Panel(int count, QJsonArray data, Obj labels) : n(count), rows(data), notes(labels) {
        setObjectName("panel");
        setMinimumHeight(156);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName("Ethernet port map. Use arrow keys to select a port.");
    }
    QRectF rectFor(int p) const {
        int cols = n / 2;
        double gap = 8;
        double slot = (width() - 32 - gap * (cols / 6 - 1)) / cols;
        return {16 + (p / 2) * slot + (p / 12) * gap, p % 2 ? 88. : 35., slot - 3, 37};
    }
    void paintEvent(QPaintEvent*) override {
        QPainter a(this);
        a.setRenderHint(QPainter::Antialiasing);
        a.setBrush(QColor("#19191c"));
        a.setPen(QColor(line));
        a.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 10, 10);
        for (int p = 0; p < n; p++) {
            QRectF r = rectFor(p);
            Obj o = port(rows, p);
            bool active = p == selection;
            a.setPen(QPen(QColor(active ? accent : "#505a5b"), active ? 2 : 1));
            a.setBrush(QColor(active ? "#614735" : "#343439"));
            a.drawRoundedRect(r, 4, 4);
            QRectF jack = r.adjusted(4, 8, -4, -9);
            a.fillRect(jack, QColor("#0f1315"));
            a.fillRect(QRectF(jack.center().x() - 4, jack.bottom(), 8, 4), QColor("#0f1315"));
            a.fillRect(QRectF(r.left() + 3, r.top() + 3, 7, 3), linkColor(o));
            a.fillRect(QRectF(r.right() - 10, r.top() + 3, 7, 3),
                       QColor(o["poe"] == "on"      ? accent
                              : o["poe"] == "fault" ? red
                                                    : "#42494b"));
            a.setPen(QColor("#89785a"));
            for (int j = 0; j < 8; j++) {
                auto x = jack.left() + 2 + (jack.width() - 4) * j / 7;
                a.drawLine(QPointF(x, jack.top() + 1), QPointF(x, jack.top() + 5));
            }
            a.setPen(QColor(active ? accent : notes.contains(QString::number(p)) ? blue : muted));
            a.setFont(fontFor(12, true, true));
            a.drawText(QRectF(r.left() - 1, p % 2 ? 128. : 11., r.width() + 2, 20), Qt::AlignCenter,
                       QString::number(p));
        }
    }
    void pick(int k) {
        selection = qBound(0, k, n - 1);
        update();
        choose(selection);
    }
    void mousePressEvent(QMouseEvent* e) override {
        for (int i = 0; i < n; i++)
            if (rectFor(i).adjusted(-1, -10, 1, 10).contains(e->position())) {
                pick(i);
                break;
            }
    }
    void keyPressEvent(QKeyEvent* e) override {
        switch (e->key()) {
        case Qt::Key_Left:
            pick(selection - 2);
            break;
        case Qt::Key_Right:
            pick(selection + 2);
            break;
        case Qt::Key_Down:
            pick(selection | 1);
            break;
        case Qt::Key_Up:
            pick(selection & ~1);
            break;
        default:
            QWidget::keyPressEvent(e);
        }
    }
};
// The sidebar, equipment list and VM table share one small family of outline symbols.
QIcon symbol(QString kind, QString tone = fg) {
    QPixmap pix(48, 48);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.scale(2, 2);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(tone), 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto box = [&](int x, int y, int w, int h) { p.drawRoundedRect(QRectF(x, y, w, h), 1.9, 1.9); };
    auto edge = [&](int x, int y, int a, int b) { p.drawLine(QPointF(x, y), QPointF(a, b)); };
    if (kind == "pve") {
        for (int y : {4, 14}) {
            box(3, y, 18, 6);
            edge(6, y + 3, 7, y + 3);
            edge(16, y + 3, 18, y + 3);
        }
    } else if (kind == "opn") {
        box(2, 11, 20, 8);
        edge(6, 11, 6, 4);
        edge(18, 11, 18, 4);
        edge(6, 15, 7, 15);
        edge(11, 15, 12, 15);
        edge(16, 15, 17, 15);
    } else if (kind == "home") {
        p.drawPolyline(QPolygonF{{3, 10},
                                 {12, 3},
                                 {21, 10},
                                 {21, 21},
                                 {15, 21},
                                 {15, 14},
                                 {9, 14},
                                 {9, 21},
                                 {3, 21},
                                 {3, 10}});
    } else if (kind == "files") {
        p.drawPolygon(QPolygonF{{3, 5}, {9, 5}, {11, 7}, {21, 7}, {21, 20}, {3, 20}});
        edge(3, 10, 21, 10);
    } else if (kind == "cables") {
        box(9, 2, 6, 5);
        box(2, 16, 7, 5);
        box(15, 16, 7, 5);
        edge(12, 7, 12, 12);
        edge(5, 12, 19, 12);
        edge(5, 12, 5, 16);
        edge(19, 12, 19, 16);
    } else if (kind == "history") {
        p.drawArc(QRectF(3, 3, 18, 18), 165 * 16, -320 * 16);
        edge(2, 4, 2, 10);
        edge(2, 10, 8, 10);
        edge(12, 7, 12, 12);
        edge(12, 12, 16, 14);
    } else if (kind == "team") {
        p.drawEllipse(QRectF(8, 3, 8, 8));
        p.drawArc(QRectF(4, 14, 16, 14), 0, 180 * 16);
    } else if (kind == "code") {
        box(5, 10, 14, 11);
        p.drawArc(QRectF(8, 3, 8, 8), 0, 180 * 16);
        edge(8, 7, 8, 10);
        edge(16, 7, 16, 10);
        edge(12, 14, 12, 17);
    } else if (kind == "check") {
        p.drawEllipse(QRectF(2, 2, 20, 20));
        p.drawEllipse(QRectF(8, 2, 8, 20));
        edge(2, 12, 22, 12);
    } else if (kind == "close") {
        edge(6, 6, 18, 18);
        edge(6, 18, 18, 6);
    } else if (kind == "all") {
        for (int i : {3, 13})
            for (int j : {3, 13})
                box(i, j, 8, 8);
    } else if (kind == "plus") {
        edge(5, 12, 19, 12);
        edge(12, 5, 12, 19);
    } else if (kind == "search") {
        p.drawEllipse(QRectF(3, 3, 13, 13));
        edge(14, 14, 21, 21);
    } else if (kind == "edit") {
        edge(4, 15, 16, 3);
        edge(16, 3, 21, 8);
        edge(21, 8, 9, 20);
        edge(9, 20, 3, 21);
        edge(3, 21, 4, 15);
        edge(13, 6, 18, 11);
    } else if (kind == "next") {
        edge(10, 6, 16, 12);
        edge(16, 12, 10, 18);
    } else if (kind == "qemu") {
        box(2, 4, 20, 13);
        edge(12, 17, 12, 21);
        edge(7, 21, 17, 21);
    } else if (kind == "lxc") {
        p.drawPolygon(QPolygonF{{12, 2}, {21, 7}, {21, 17}, {12, 22}, {3, 17}, {3, 7}});
        edge(3, 7, 12, 12);
        edge(12, 12, 21, 7);
        edge(12, 12, 12, 22);
    } else if (kind == "disk") {
        box(3, 4, 18, 16);
        edge(3, 14, 21, 14);
        edge(6, 17, 7, 17);
    } else if (kind == "refresh") {
        p.drawArc(QRectF(4, 4, 16, 16), 40 * 16, 287 * 16);
        edge(19, 2, 19, 8);
        edge(19, 8, 13, 8);
    } else if (kind == "import") {
        edge(12, 3, 12, 15);
        edge(7, 10, 12, 15);
        edge(12, 15, 17, 10);
        edge(3, 15, 3, 20);
        edge(3, 20, 21, 20);
        edge(21, 20, 21, 15);
    } else {
        box(2, 6, 20, 12);
        for (int i : {5, 9, 13, 17})
            edge(i, 11, i + 1, 11);
        edge(6, 15, 18, 15);
    }
    return QIcon(pix);
}
QLabel* image(QString name, QString color = muted, int size = 19) {
    auto w = new QLabel;
    w->setFixedSize(size, size);
    w->setPixmap(symbol(name, color).pixmap(size, size));
    return w;
}
QFrame* rule() {
    auto w = new QFrame;
    w->setFixedHeight(1);
    w->setStyleSheet("background:#4a4a4d;border:none;");
    return w;
}
QString duration(double sec) {
    int minutes = int(sec / 60);
    if (minutes < 60)
        return QString::number(minutes) + "m";
    if (minutes < 1440)
        return QString::number(minutes / 60) + "h " + QString::number(minutes % 60) + "m";
    return QString::number(minutes / 1440) + "d " + QString::number((minutes / 60) % 24) + "h";
}
QString speedLabel(QString raw) {
    if (raw.startsWith("1000base", Qt::CaseInsensitive))
        return "1 Gbps";
    if (raw.startsWith("2500base", Qt::CaseInsensitive))
        return "2.5 Gbps";
    return raw.isEmpty() ? "—" : raw;
}
QString friendly(QString s) {
    if (s.isEmpty())
        return "Unknown";
    s[0] = s.at(0).toUpper();
    return s;
}
void reading(QVBoxLayout* body, QString key, QString val, QString color = fg) {
    auto r = row();
    r->addWidget(label(key, 14, muted));
    r->addStretch();
    r->addWidget(label(val, 15, color, true));
    body->addLayout(r);
}
QWidget* surface() {
    auto w = new QFrame;
    w->setObjectName("surface");
    return w;
}
void actionIcon(QPushButton* b, QString icon, QString title) {
    b->setToolTip(title);
    b->setAccessibleName(title);
    b->setIcon(symbol(icon));
    b->setIconSize({19, 19});
    b->setFixedSize(36, 36);
    b->setProperty("tool", true);
}
} // namespace

Window::Window(QString path) : inventory(path) {
    setWindowTitle("JoeyRack");
    setObjectName("root");
    setMinimumSize(848, 540);
    resize(1056, 893);
    setFont(fontFor(15));
    setStyleSheet(R"(
    QWidget{color:#f5f5f6;}QWidget#root,QDialog,QMessageBox,QInputDialog,QMenu{background:#222226;}
    QFrame#sidebar{background:#2e2e32;border-right:1px solid #19191c;}
    QFrame#surface{background:#363639;border:0;border-radius:12px;}
    QFrame#classicHeader{background:#303034;border-bottom:1px solid #171719;}
    QPushButton[tile=true],QPushButton[service=true]{background:#363639;border:none;padding:0;border-radius:12px;}
    QPushButton[tile=true]:hover,QPushButton[service=true]:hover{background:#424247;}
    QPushButton[tile=true]:focus,QPushButton[service=true]:focus{border:2px solid #85baff;}
    QListWidget#results{background:#222226;border:0;outline:0;padding:16px;}
    QListWidget#results::item{padding:13px;border-radius:8px;}
    QListWidget#results::item:selected{background:#414148;}
    QLineEdit#globalSearch{border:1px solid #85baff;background:#3d3d40;padding:6px 11px;border-radius:9px;}
    QPushButton,QComboBox,QLineEdit{background:#39393e;border:1px solid transparent;border-radius:8px;padding:6px 12px;}
    QPushButton:hover{background:#48484e;} QPushButton:pressed{background:#505058;}
    QLineEdit{padding:7px 10px;selection-background-color:#31588c;}
    QPushButton:focus,QLineEdit:focus,QComboBox:focus{border:1px solid #85baff;}
    QPushButton:disabled{color:#8d8d94;} QPushButton#save{background:#3584e4;color:white;font-weight:600;}
    QPushButton[tool=true]{background:transparent;padding:0;border-radius:8px;}
    QPushButton[tool=true]:hover{background:#45454a;}
    QPushButton[nav="yes"]{text-align:left;color:#eeeeef;background:transparent;padding:8px 11px;}
    QPushButton[nav="yes"]:hover{background:#3a3a3f;}QPushButton[active="yes"]{background:#424246;font-weight:600;color:white;}
    QPushButton#deviceRow{background:transparent;border:0;padding:0;text-align:left;}
    QPushButton#deviceRow:hover,QPushButton#deviceRow:focus{background:#3a3a40;}
    QPushButton[tab=true]{padding:5px 13px;border-radius:6px;color:#c3c3ca;background:transparent;}
    QPushButton[tab=true]:hover{background:#333338;}
    QPushButton[tab=true]:checked{background:#414146;color:white;font-weight:600;}
    QScrollArea,QScrollArea>QWidget>QWidget{background:transparent;border:none;}
    QScrollBar:vertical{width:8px;background:transparent;}QScrollBar::handle:vertical{background:#626268;border-radius:4px;min-height:25px;}
    QScrollBar::add-line,QScrollBar::sub-line{height:0;}
    QComboBox QAbstractItemView{background:#363639;selection-background-color:#365177;}
    QMenu::item{padding:8px 16px;}QMenu::item:selected{background:#444449;}
    )");
    auto base = row(this);
    base->setSpacing(0);
    auto side = new QFrame;
    side->setObjectName("sidebar");
    side->setFixedWidth(216);
    auto lane = col(side);
    lane->setSpacing(0);
    auto brand = row(nullptr, 24, 0);
    auto title = label("JoeyRack", 18, fg, true);
    title->setFixedHeight(56);
    brand->addWidget(image("home", blue, 21));
    brand->addWidget(title, 1);
    lane->addLayout(brand);
    auto rail = new QScrollArea;
    rail->setWidgetResizable(true);
    rail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto shell = new QWidget;
    nav = col(shell, 10, 8);
    nav->setSpacing(3);
    rail->setWidget(shell);
    lane->addWidget(rail, 1);
    base->addWidget(side);
    setWindowIcon(symbol("home", blue));
    auto main = col();
    main->setSpacing(0);
    base->addLayout(main, 1);
    auto header = new QFrame;
    header->setObjectName("classicHeader");
    header->setFixedHeight(52);
    auto h = row(header, 14, 0);
    bar = new QStackedWidget;
    bar->setObjectName("classicBar");
    bar->setFixedHeight(52);
    h->addWidget(bar);
    main->addWidget(header);
    auto normal = new QWidget;
    auto strip = row(normal);
    auto search = button({}, "searchRack");
    actionIcon(search, "search", "Search JoeyRack (Ctrl+K)");
    strip->addWidget(search);
    caption = label("All", 15, fg, true);
    caption->setAlignment(Qt::AlignCenter);
    strip->addWidget(caption, 1);
    auto add = button({}, "add");
    actionIcon(add, "plus", "Add device (Ctrl+N)");
    add->setShortcut(QKeySequence::New);
    connect(add, &QPushButton::clicked, this, [this] {
        searchMode(false);
        editDevice();
    });
    strip->addWidget(add);
    bar->addWidget(normal);
    auto searching = new QWidget;
    auto sr = row(searching);
    query = new QLineEdit;
    query->setObjectName("globalSearch");
    query->setPlaceholderText("Search devices, guests, ports and tools");
    query->addAction(symbol("search"), QLineEdit::LeadingPosition);
    auto close = query->addAction(symbol("close"), QLineEdit::TrailingPosition);
    sr->addWidget(query);
    bar->addWidget(searching);
    stack = new QStackedWidget;
    main->addWidget(stack, 1);
    results = new QListWidget;
    results->setObjectName("results");
    stack->addWidget(results);
    content = new QWidget;
    page = col(content);
    stack->addWidget(content);
    page->setSpacing(18);
    constrainWidth();
    detailHead = new QWidget;
    auto head = row(detailHead);
    page->addWidget(detailHead);
    auto titles = col();
    titles->setSpacing(4);
    titles->addWidget(heading = label("", 23, fg, true));
    titles->addWidget(sub = label("", 13, muted));
    head->addLayout(titles, 1);
    actions = row();
    actions->setSpacing(5);
    head->addLayout(actions);
    scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto inner = new QWidget;
    body = col(inner);
    body->setSpacing(13);
    scroll->setWidget(inner);
    page->addWidget(scroll, 1);
    loaded = inventory.load();
    add->setEnabled(loaded);
    openDevice();
    setFocus(Qt::OtherFocusReason);
    connect(search, &QPushButton::clicked, this, [this] { searchMode(true); });
    connect(close, &QAction::triggered, this, [this] { searchMode(false); });
    connect(query, &QLineEdit::textChanged, this, [this] { findItems(); });
    auto choose = [this](QListWidgetItem* it) {
        if (!it || !(it->flags() & Qt::ItemIsEnabled))
            return;
        auto target = it->data(Qt::UserRole).toString();
        auto rec = it->data(Qt::UserRole + 1).toJsonObject();
        searchMode(false);
        if (rec.contains("_pool"))
            details(rec, rec["_pool"].toBool());
        else {
            go(target);
            if (rec.contains("_port")) {
                if (auto panel = findChild<QWidget*>("panel"))
                    static_cast<Panel*>(panel)->pick(rec["_port"].toInt());
            }
        }
    };
    connect(results, &QListWidget::itemClicked, this, choose);
    connect(query, &QLineEdit::returnPressed, this, [=, this] { choose(results->currentItem()); });
    auto hot = [this](QKeySequence key, std::function<void()> act) {
        connect(new QShortcut(key, this), &QShortcut::activated, this, std::move(act));
    };
    hot(QKeySequence("Ctrl+K"), [this] { searchMode(true); });
    hot(QKeySequence::Find, [this] {
        auto f = findChild<QLineEdit*>("findGuest");
        if (f && f->isVisible()) {
            f->setFocus();
            f->selectAll();
        } else
            searchMode(true);
    });
    hot(QKeySequence("Alt+Left"), [this] { openDevice(); });
    hot(QKeySequence("Ctrl+1"), [this] { openDevice(); });
    for (auto key : {Qt::Key_Escape, Qt::Key_Up, Qt::Key_Down}) {
        auto shortcut = new QShortcut(QKeySequence(key), query);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, key] {
            if (key == Qt::Key_Escape)
                searchMode(false);
            else if (results->count())
                results->setCurrentRow(qBound(0, results->currentRow() + (key == Qt::Key_Up ? -1 : 1),
                                              int(results->count()) - 1));
        });
    }
}
void Window::constrainWidth() {
    if (!page)
        return;
    int side = width() <= 910 ? 184 : 216;
    findChild<QFrame*>("sidebar")->setFixedWidth(side);
    int edge = qMax(width() <= 1120 ? 20 : 28, (width() - side - 1154) / 2);
    page->setContentsMargins(edge, width() <= 1120 ? 20 : 23, edge, 16);
    for (auto tile : content->findChildren<QPushButton*>())
        if (tile->property("tile").toBool()) {
            tile->setFixedHeight(width() <= 1120 ? 94 : 123);
            for (auto l : tile->findChildren<QLabel*>())
                if (l->property("tileDetail").toBool())
                    l->setVisible(width() > 1120);
        }
}
void Window::resizeEvent(QResizeEvent* ev) {
    QWidget::resizeEvent(ev);
    constrainWidth();
}
void Window::problem(QString msg) {
    QMessageBox b(QMessageBox::Warning, "JoeyRack", msg, QMessageBox::Ok, this);
    b.setTextFormat(Qt::PlainText);
    b.exec();
}
void Window::updateNavigation() {
    clear(nav);
    auto item = [this](QString name, QString id, QString icon) {
        auto b = button("  " + name.replace("&", "&&"), "nav" + id);
        b->setFont(fontFor(14, true));
        b->setFixedHeight(42);
        b->setIcon(symbol(icon, id == selected ? blue : fg));
        b->setIconSize({18, 18});
        b->setProperty("nav", "yes");
        if (id == selected)
            b->setProperty("active", "yes");
        connect(b, &QPushButton::clicked, this, [this, id] { go(id); });
        nav->addWidget(b);
    };
    item("All", {}, "all");
    if (!selected.isEmpty()) {
        item("Shared files", "files", "files");
        item("Guests", "guests", "qemu");
        item("Storage", "pools", "disk");
        item("Cable map", "cables", "cables");
        item("Changes", "history", "history");
        nav->addSpacing(18);
        for (auto d : inventory.devices)
            item(safe(text(d, "title"), 17), text(d, "id"), text(d, "kind"));
    }
    nav->addStretch();
}
void Window::newPage(QString target, QString title) {
    searchMode(false);
    if (target != selected)
        currentPort = 0;
    selected = target;
    caption->setText(title);
    stack->setCurrentWidget(content);
    if (files && target != "files")
        if (auto code = files->findChild<QLineEdit*>("sharedCode"))
            code->setText({});
    if (extra) {
        stack->removeWidget(extra);
        extra->deleteLater();
        extra = nullptr;
    }
    clear(body);
    body->setSpacing(13);
    clear(actions);
    detailHead->hide();
    scroll->verticalScrollBar()->setValue(0);
    updateNavigation();
}
void Window::openDevice(QString id) {
    newPage(id, id.isEmpty() ? "All tools" : "Device");
    if (id.isEmpty()) {
        overview();
        return;
    }
    detailHead->show();
    auto d = inventory.get(id);
    auto s = d["snapshot"].toObject();
    auto k = text(d, "kind");
    heading->setText(safe(text(d, "title"), 26));
    sub->setText(Inventory::type(k) +
                 (k == "opn" && !s.isEmpty() ? " " + text(s, "version") : QString()) +
                 (s.isEmpty() ? "   ·   No readings yet" : "   ·   Saved " + date(s)));
    auto edit = button({});
    actionIcon(edit, "edit", "Edit device");
    actions->addWidget(edit);
    connect(edit, &QPushButton::clicked, this, [this, id] { editDevice(id); });
    bool local = text(d, "host").isEmpty();
    auto collect = button(busy ? "Reading…" : local ? " Import…" : " Refresh");
    collect->setIcon(symbol(local ? "import" : "refresh"));
    collect->setEnabled(!busy);
    actions->addWidget(collect);
    connect(collect, &QPushButton::clicked, this, [this, id, local] {
        if (local)
            importSnapshot(id);
        else
            refresh(id);
    });
    if (k == "pve")
        compute(d);
    else
        network(d);
}
namespace {
struct Link {
    QString id, title, icon, description;
};
const QList<Link> everyday = {{"files", "Files", "files", "Shared folder"},
                              {"guests", "Guests", "qemu", "VMs and containers"},
                              {"pools", "Storage", "disk", "Capacity by node"},
                              {"cables", "Cable map", "cables", "Ports and endpoints"},
                              {"history", "Changes", "history", "Alerts and history"}};
const QList<Link> team = {{"code", "Access code", "code", "Sign in on another device"},
                          {"check", "Connection", "check", "Team access and Mullvad exit"},
                          {"team", "Team home", "home", "Open in browser"},
                          {"members", "Manage team", "team", "Members and invitations"}};
const QList<Link> tools = {{"add", "Add device", "plus", "Switch, router or Proxmox"},
                           {"search", "Search", "search", "Find a port, guest or device"},
                           {"notes", "Rack notes", "edit", "Private maintenance log"},
                           {"backup", "Save a copy", "import", "Export the local inventory"}};
QList<Obj> collectEntries(const Inventory& inv, QString key) {
    QList<Obj> out;
    for (auto d : inv.devices) {
        auto snap = d["snapshot"].toObject();
        for (auto v : snap[key].toArray()) {
            auto o = v.toObject();
            o["_source"] = d["id"];
            o["_pool"] = key == "pools";
            out << o;
        }
    }
    return out;
}
class Reflow : public QWidget {
    QGridLayout* grid;
    QList<QWidget*> blocks;
    int last = 0;
    bool tiles;

  public:
    Reflow(bool tiles) : tiles(tiles) {
        grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setVerticalSpacing(tiles ? 10 : 22);
    }
    void append(QWidget* w) {
        blocks.append(w);
        grid->addWidget(w, 0, blocks.size() - 1, Qt::AlignTop);
    }
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        int width = window()->width();
        int cols = tiles ? (width <= 910 ? 3 : 5) : (width <= 910 ? 1 : 2);
        grid->setHorizontalSpacing(width <= 1120 ? (tiles ? 10 : 14) : (tiles ? 14 : 20));
        if (last == cols)
            return;
        last = cols;
        for (auto b : blocks)
            grid->removeWidget(b);
        for (int i = 0; i < blocks.size(); i++) {
            grid->setColumnStretch(i, i < cols ? 1 : 0);
            grid->addWidget(blocks[i], i / cols, i % cols, Qt::AlignTop);
        }
    }
};
} // namespace
void Window::overview() {
    body->setSpacing(0);
    auto title = label("Everyday", 23, fg, true);
    title->setContentsMargins(4, 0, 0, 0);
    title->setFixedHeight(33);
    body->addWidget(title);
    body->addSpacing(10);
    auto tiles = new Reflow(true);
    body->addWidget(tiles);
    for (auto link : everyday) {
        auto b = button({}, "tile" + QString(link.title).remove(' '));
        b->setProperty("tile", true);
        b->setFixedHeight(108);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setAccessibleName(link.title);
        auto l = col(b, 14, 13);
        l->setSpacing(0);
        auto line = row();
        line->addWidget(image(link.icon, blue, 34));
        line->addStretch();
        line->addWidget(image("next", muted, 15), 0, Qt::AlignTop);
        l->addLayout(line);
        l->addStretch();
        l->addWidget(label(link.id == "cables" ? "Cable map" : link.title, 15, fg, true));
        auto warnings = link.id == "history" ? healthCount(inventory) : 0;
        auto detail =
            label(warnings ? QString("%1 saved warning%2").arg(warnings).arg(warnings == 1 ? "" : "s")
                           : link.description,
                  13, warnings ? accent : muted);
        detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        detail->setProperty("tileDetail", true);
        l->addWidget(detail);
        for (auto child : b->findChildren<QLabel*>())
            child->setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(b, &QPushButton::clicked, this, [this, link] { go(link.id); });
        tiles->append(b);
    }
    body->addSpacing(18);
    auto groups = new Reflow(false);
    body->addWidget(groups);
    auto group = [&](QString title, const QList<Link>& rows) {
        auto outer = new QWidget;
        auto l = col(outer);
        l->setSpacing(10);
        auto h = label(title, 17, fg, true);
        h->setContentsMargins(4, 0, 0, 0);
        h->setFixedHeight(25);
        l->addWidget(h);
        auto card = surface();
        auto list = col(card);
        list->setSpacing(0);
        l->addWidget(card);
        for (auto link : rows) {
            if (list->count())
                list->addWidget(rule());
            bool device = !QUuid(link.id).isNull();
            auto b = button({}, device ? "deviceRow" : "action" + link.id);
            b->setProperty("service", true);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            b->setFixedHeight(64);
            b->setAccessibleName(link.title);
            auto r = row(b, 16, 8);
            r->setSpacing(14);
            r->addWidget(image(link.icon, blue, 21));
            auto names = col();
            names->setSpacing(2);
            names->addStretch();
            for (bool main : {true, false}) {
                auto text = main ? link.title : link.description;
                auto v = label(text, main ? 15 : 13, main ? fg : muted, main);
                v->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                names->addWidget(v);
            }
            names->addStretch();
            r->addLayout(names, 1);
            r->addWidget(image("next", muted, 16));
            b->setToolTip((link.title + "\n" + link.description).toHtmlEscaped());
            for (auto child : b->findChildren<QLabel*>())
                child->setAttribute(Qt::WA_TransparentForMouseEvents);
            connect(b, &QPushButton::clicked, this, [this, link] { go(link.id); });
            if (!loaded && (link.id == "add" || link.id == "backup"))
                b->setEnabled(false);
            list->addWidget(b);
        }
        groups->append(outer);
    };
    QList<Link> network, servers;
    for (auto d : inventory.devices) {
        QString k = text(d, "kind");
        auto snap = d["snapshot"].toObject();
        auto desc = Inventory::type(k);
        auto ports = snap["ports"].toArray();
        auto guests = snap["guests"].toArray();
        if (!snap.isEmpty()) {
            if (k == "pve")
                desc += QString(" · %1 of %2 running")
                            .arg(count(guests, "state", "running"))
                            .arg(guests.size());
            else
                desc +=
                    QString(" · %1 of %2 links up").arg(count(ports, "link", "up")).arg(ports.size());
        }
        (k == "pve" ? servers : network).append(Link{text(d, "id"), text(d, "title"), k, desc});
    }
    network.append({"ports", "Port list", "cables", "Links, power and labels"});
    network.append({"check", "Connection", "check", "Team access and Mullvad exit"});
    servers.append({"capacity", "Capacity", "lxc", "Plan memory for a new guest"});
    auto access = team;
    access.removeAt(1);
    group("Network", network);
    group("Servers", servers);
    group("Team", access);
    group("Tools", tools);
    body->addSpacing(15);
    if (!loaded)
        body->addWidget(label(inventory.error, 14, red));
    else {
        QDateTime latest;
        for (auto d : inventory.devices) {
            auto t = QDateTime::fromString(d["snapshot"].toObject()["at"].toString(), Qt::ISODate);
            if (t.isValid() && (!latest.isValid() || t > latest))
                latest = t;
        }
        if (latest.isValid()) {
            auto foot =
                label("Latest snapshot: " + latest.toLocalTime().toString("MMM d, h:mm AP"), 13, muted);
            foot->setContentsMargins(4, 0, 0, 0);
            body->addWidget(foot);
        }
    }
    body->addStretch();
    constrainWidth();
}
void Window::searchMode(bool open) {
    if (open) {
        if (!bar->currentIndex())
            beforeSearch = stack->currentWidget();
        bar->setCurrentIndex(1);
        stack->setCurrentWidget(results);
        query->clear();
        query->setFocus();
        findItems();
    } else if (bar->currentIndex()) {
        bar->setCurrentIndex(0);
        stack->setCurrentWidget(beforeSearch ? beforeSearch : content);
        beforeSearch = nullptr;
        setFocus();
    }
}
void Window::findItems() {
    results->clear();
    auto needle = query->text().trimmed();
    auto add = [this, &needle](QString name, QString desc, QString icon, QString target, Obj data = {}) {
        if (!(name + " " + desc).contains(needle, Qt::CaseInsensitive))
            return;
        auto item = new QListWidgetItem(symbol(icon, blue), name + "     " + desc, results);
        item->setData(Qt::UserRole, target);
        item->setData(Qt::UserRole + 1, data);
    };
    add("Capacity", "Plan memory for a new guest", "lxc", "capacity");
    add("Port list", "Links and power", "cables", "ports");
    for (auto a : everyday + tools + team)
        if (a.id != "search")
            add(a.title, a.description, a.icon, a.id);
    for (auto d : inventory.devices) {
        auto title = text(d, "title"), id = text(d, "id"), kind = text(d, "kind");
        add(title, Inventory::type(kind), kind, id);
        int n = Inventory::ports(kind);
        auto ports = d["snapshot"].toObject()["ports"].toArray();
        for (int i = 0; i < (n ? n : ports.size()); i++) {
            auto portName = n ? "ge-0/0/" + QString::number(i) : text(ports[i].toObject(), "name");
            auto note = d["notes"].toObject()[QString::number(i)].toString();
            add(portName + "  " + note, title, kind, id, {{"_port", i}});
        }
    }
    for (auto o : collectEntries(inventory, "guests") + collectEntries(inventory, "pools")) {
        bool pool = o["_pool"].toBool();
        auto type =
            pool ? "Storage" : text(o, "type").toUpper() + " " + QString::number(o["id"].toInt());
        add(text(o, "name"), type + " · " + text(o, "node") + " · " + text(o, "state"),
            pool ? "disk" : text(o, "type"), text(o, "_source"), o);
    }
    if (results->count())
        results->setCurrentRow(0);
    else {
        auto item = new QListWidgetItem("No matches", results);
        item->setFlags(Qt::NoItemFlags);
    }
}
void Window::showMachines(bool storage) {
    newPage(storage ? "pools" : "guests", "Proxmox");
    QJsonArray guests, pools;
    for (auto obj : collectEntries(inventory, "guests"))
        guests.append(obj);
    for (auto obj : collectEntries(inventory, "pools"))
        pools.append(obj);
    records(guests, pools);
    if (storage)
        findChild<QPushButton*>("storage")->click();
}
void Window::details(Obj o, bool pool) {
    auto id = o["_source"].toString(selected);
    auto device = inventory.get(id);
    QDialog dlg(this);
    dlg.setWindowTitle(pool ? "Storage" : "Guest");
    auto l = col(&dlg, 24, 22);
    dlg.setMinimumWidth(420);
    l->setSpacing(15);
    l->addWidget(label(safe(text(o, "name")), 22, fg, true));
    reading(l, "Device", safe(text(device, "title")));
    reading(l, "Node", safe(text(o, "node")));
    reading(l, "State", friendly(text(o, "state")));
    if (!pool)
        reading(l, text(o, "type") == "lxc" ? "Container ID" : "Virtual machine ID",
                QString::number(o["id"].toInt()));
    else if (o["total"].toDouble() > 0 && o["used"].isDouble()) {
        double total = o["total"].toDouble(), used = o["used"].toDouble();
        reading(l, "Used", dataSize(used) + " of " + dataSize(total));
        meter(l, used / total, blue);
        reading(l, "Available", dataSize(total - used));
    }
    reading(l, "Saved", date(device["snapshot"].toObject()));
    auto row1 = row();
    auto open = button("Open device");
    auto done = button("Done");
    row1->addWidget(open);
    row1->addStretch();
    row1->addWidget(done);
    l->addLayout(row1);
    connect(done, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(open, &QPushButton::clicked, &dlg, &QDialog::accept);
    if (dlg.exec() == QDialog::Accepted)
        openDevice(id);
}
void Window::go(QString target) {
    if (target.isEmpty() || !QUuid(target).isNull()) {
        openDevice(target);
        return;
    }
    if (target == "search") {
        searchMode(true);
        return;
    }
    if (target == "add") {
        if (loaded)
            editDevice();
        else
            problem(inventory.error);
        return;
    }
    if (target == "guests" || target == "pools") {
        showMachines(target == "pools");
        return;
    }
    if (target == "files") {
        newPage(target, "Shared files");
        if (!files) {
            files = sharedFilesPage(configured(Sites::shared) ? QUrl(Sites::shared) : QUrl(), stack);
            if (!configured(Sites::shared)) {
                for (auto message : files->findChildren<QLabel*>("sharedMessage"))
                    message->setText("Set the Shared origin in app/sites.h and rebuild to sign in.");
            }
            stack->addWidget(files);
            auto card = files->findChild<QFrame*>("sharedCard");
            auto access = button("Get a code from Team", "newCode");
            access->setEnabled(configured(Sites::team));
            card->layout()->addWidget(access);
            connect(access, &QPushButton::clicked, this, &Window::showAccess);
        }
        stack->setCurrentWidget(files);
        if (auto code = files->findChild<QLineEdit*>("sharedCode"); code && code->isVisible())
            code->setFocus();
        return;
    }
    if (target == "history" || target == "cables") {
        bool history = target == "history";
        newPage(target, history ? "Changes" : "Cable map");
        auto inspect = [this](QString id) {
            if (!inventory.get(id).isEmpty())
                openDevice(id);
        };
        extra = history ? historyPage(inventory, inspect, stack) : cablesPage(inventory, inspect, stack);
        stack->addWidget(extra);
        stack->setCurrentWidget(extra);
        return;
    }
    if (target == "capacity") {
        newPage(target, "Capacity");
        body->addWidget(label("Plan memory", 23, fg, true));
        auto plan = row();
        plan->addWidget(label("New guest", 15, fg, true));
        auto request = new QSpinBox;
        request->setObjectName("memoryRequest");
        request->setRange(1, 65536);
        request->setValue(2);
        request->setSuffix(" GiB");
        request->setStyleSheet("background:#363639;border:none;padding:8px;border-radius:7px;");
        request->setButtonSymbols(QAbstractSpinBox::NoButtons);
        request->setAlignment(Qt::AlignCenter);
        auto less = button("−"), more = button("+");
        less->setAccessibleName("Reduce requested memory");
        more->setAccessibleName("Increase requested memory");
        connect(less, &QPushButton::clicked, request, &QSpinBox::stepDown);
        connect(more, &QPushButton::clicked, request, &QSpinBox::stepUp);
        plan->addWidget(less);
        plan->addWidget(request);
        plan->addWidget(more);
        plan->addStretch();
        plan->addWidget(label("Based on saved usage", 13, muted));
        body->addLayout(plan);
        int nodes = 0;
        for (auto d : inventory.devices) {
            auto s = d["snapshot"].toObject();
            for (auto v : s["nodes"].toArray()) {
                auto node = v.toObject();
                nodes++;
                auto box = surface();
                auto l = col(box, 18, 16);
                auto head = row();
                head->addWidget(image("pve", blue));
                head->addWidget(label(safe(text(node, "name"), 20), 16, fg, true), 1);
                head->addWidget(label(safe(text(d, "title"), 24) + " · " + date(s), 13, muted));
                l->addLayout(head);
                auto ram = node["maxmem"].toDouble(), used = node["mem"].toDouble();
                if (!node["online"].toBool() || ram <= 0 || !node["mem"].isDouble()) {
                    l->addWidget(label("No online memory reading", 14, muted));
                } else {
                    auto estimate = label("", 15, fg, true);
                    estimate->setObjectName("fits");
                    auto line = row();
                    line->addWidget(label(dataSize(used) + " used of " + dataSize(ram), 14, muted), 1);
                    line->addWidget(estimate);
                    l->addLayout(line);
                    meter(l, used / ram, blue);
                    auto bar = l->itemAt(l->count() - 1)->widget();
                    auto update = [=](int gib) {
                        auto after = used + 1073741824. * gib;
                        auto left = ram - after;
                        estimate->setText(QString::number(std::abs(left) / 1073741824., 'f', 1) +
                                          (left >= 0 ? " GiB left" : " GiB short"));
                        estimate->setStyleSheet(QString("color:%1").arg(left < 0 ? red : blue));
                        auto pb = qobject_cast<QProgressBar*>(bar);
                        pb->setValue(qRound(1000 * qBound(0., after / ram, 1.)));
                    };
                    connect(request, &QSpinBox::valueChanged, box, update);
                    update(request->value());
                }
                body->addWidget(box);
            }
        }
        if (!nodes)
            body->addWidget(label("No Proxmox nodes saved yet.", 15, muted));
        body->addStretch();
        return;
    }
    if (target == "ports") {
        newPage(target, "Port list");
        auto f = new QLineEdit;
        f->setPlaceholderText("Filter by device, port, link, PoE or label");
        f->setClearButtonEnabled(true);
        f->setObjectName("portFilter");
        body->addWidget(f);
        auto t = new QTableWidget(0, 5);
        t->setObjectName("portList");
        t->setHorizontalHeaderLabels({"Device", "Port", "Link", "Speed / PoE", "Label"});
        t->verticalHeader()->hide();
        t->verticalHeader()->setDefaultSectionSize(46);
        auto h = t->horizontalHeader();
        h->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        h->setSectionResizeMode(0, QHeaderView::Stretch);
        h->setSectionResizeMode(4, QHeaderView::Stretch);
        h->setMinimumSectionSize(76);
        t->setColumnWidth(1, 109);
        t->setColumnWidth(2, 96);
        t->setColumnWidth(3, 152);
        t->setEditTriggers(QAbstractItemView::NoEditTriggers);
        t->setSelectionMode(QAbstractItemView::SingleSelection);
        t->setSelectionBehavior(QAbstractItemView::SelectRows);
        t->setShowGrid(false);
        t->setStyleSheet("QTableWidget{background:#222226;border:none;}QTableWidget::item{padding:0 "
                         "8px;border-bottom:1px solid "
                         "#414145;}QTableWidget::item:selected{background:#38516e;}QHeaderView::section{"
                         "background:#303034;color:#fafafa;border:0;padding:10px;}");
        body->addWidget(t, 1);
        for (auto d : inventory.devices) {
            auto kind = text(d, "kind");
            int n = Inventory::ports(kind);
            auto a = d["snapshot"].toObject()["ports"].toArray();
            for (int i = 0; i < (n ? n : a.size()); i++) {
                auto p = n ? port(a, i) : a[i].toObject();
                auto name = n ? "ge-0/0/" + QString::number(i) : text(p, "name");
                auto watts = p["watts"].isDouble()
                                 ? QString::number(p["watts"].toDouble(), 'f', 1) + " W"
                                 : QString();
                auto note = d["notes"].toObject()[QString::number(i)].toString();
                auto line =
                    QStringList{text(d, "title"),
                                name,
                                linkState(p),
                                n ? "PoE: " + friendly(text(p, "poe")) : speedLabel(text(p, "speed")),
                                watts,
                                note};
                int r = t->rowCount();
                t->insertRow(r);
                if (!watts.isEmpty())
                    line[3] += "  " + watts;
                line.removeAt(4);
                for (int j = 0; j < 5; j++) {
                    auto it = new QTableWidgetItem(line[j]);
                    if (!j) {
                        it->setIcon(symbol(kind, blue));
                        it->setData(Qt::UserRole, d["id"].toString());
                        it->setData(Qt::UserRole + 1, i);
                        it->setData(Qt::UserRole + 2, line.join(' '));
                    }
                    if (j == 2)
                        it->setForeground(QColor(p["link"] == "up" ? mint : muted));
                    it->setToolTip(line[j].toHtmlEscaped());
                    t->setItem(r, j, it);
                }
            }
        }
        if (!t->rowCount())
            f->setPlaceholderText("No ports saved yet");
        connect(f, &QLineEdit::textChanged, t, [t](QString q) {
            for (int i = 0; i < t->rowCount(); ++i)
                t->setRowHidden(
                    i,
                    !t->item(i, 0)->data(Qt::UserRole + 2).toString().contains(q, Qt::CaseInsensitive));
        });
        connect(t, &QTableWidget::cellActivated, this, [this, t](int r, int) {
            auto it = t->item(r, 0);
            if (!it)
                return;
            int i = it->data(Qt::UserRole + 1).toInt();
            openDevice(it->data(Qt::UserRole).toString());
            if (auto panel = findChild<QWidget*>("panel"))
                static_cast<Panel*>(panel)->pick(i);
        });
        return;
    }
    if (target == "team" || target == "members") {
        if (!configured(target == "team" ? Sites::team : Sites::manage)) {
            problem("Set your service origins in app/sites.h and rebuild first.");
            return;
        }
        if (!QDesktopServices::openUrl(QUrl(target == "team" ? Sites::team : Sites::manage)))
            problem("Cannot open the browser.");
        return;
    }
    if (target == "notes") {
        QDialog dlg(this);
        dlg.setWindowTitle("Rack notes");
        dlg.resize(560, 440);
        auto l = col(&dlg, 18, 18);
        auto log = new QPlainTextEdit;
        log->setObjectName("log");
        log->setStyleSheet("background:#363639;padding:12px;border:0;border-radius:10px;");
        l->addWidget(log);
        auto path = QFileInfo(inventory.file).dir().filePath("notes.txt");
        QFile f(path);
        if (f.exists() && (!f.open(QFile::ReadOnly) || f.size() > 1000000)) {
            problem("Cannot open your notes.");
            return;
        }
        auto prev = f.isOpen() ? f.readAll() : QByteArray();
        f.close();
        log->setPlainText(QString::fromUtf8(prev));
        auto buttons = row();
        l->addLayout(buttons);
        auto stamp = button("Insert date");
        buttons->addWidget(stamp);
        connect(stamp, &QPushButton::clicked, log, [log] {
            log->insertPlainText(QDateTime::currentDateTime().toString("MMM d, yyyy · h:mm AP  "));
        });
        buttons->addStretch();
        auto save = button("Save", "save");
        buttons->addWidget(save);
        connect(save, &QPushButton::clicked, &dlg, [&] {
            auto next = log->toPlainText().toUtf8();
            if (!QFileInfo(path).dir().mkpath(".")) {
                problem("Cannot create the notes folder.");
                return;
            }
            QLockFile lock(path + ".lock");
            if (!lock.tryLock() || next.size() > 1000000 ||
                (f.exists() ? (!f.open(QFile::ReadOnly) || f.readAll() != prev) : !prev.isEmpty())) {
                f.close();
                problem("Check note size or reopen the latest copy.");
                return;
            }
            f.close();
            QSaveFile file(path);
            if (!file.open(QFile::WriteOnly) ||
                !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
                file.write(next) != next.size() || !file.commit()) {
                problem("Changes not saved.");
                return;
            }
            dlg.accept();
        });
        dlg.exec();
        return;
    }
    if (target == "backup") {
        QFile source(inventory.file);
        if (!loaded || !source.open(QFile::ReadOnly)) {
            problem("No saved inventory available.");
            return;
        }
        auto path = QFileDialog::getSaveFileName(
            this, "Save private inventory as a new file",
            QDir::home().filePath("JoeyRack-" + QDate::currentDate().toString(Qt::ISODate) + ".json"),
            "Inventory (*.json)");
        if (path.isEmpty())
            return;
        auto bytes = source.readAll();
        QFile output(path);
        if (!output.open(QFile::WriteOnly | QFile::NewOnly, QFile::ReadOwner | QFile::WriteOwner) ||
            output.write(bytes) != bytes.size() || !output.flush())
            problem("Could not create a new copy. Choose an unused name.");
        return;
    }
    if (target == "code") {
        showAccess();
        return;
    }
    if (target == "check") {
        connectivity();
        return;
    }
}

namespace {
QNetworkRequest directRequest(const QString& url) {
    QNetworkRequest r{QUrl(url)};
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    r.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    r.setTransferTimeout(8000);
    return r;
}
bool success(QNetworkReply* reply) {
    return reply->error() == QNetworkReply::NoError &&
           reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
}
} // namespace
void Window::showAccess() {
    if (!configured(Sites::team)) {
        problem("Set the Team origin in app/sites.h and rebuild first.");
        return;
    }
    QDialog box(this);
    box.setWindowTitle("Access code");
    box.setMinimumWidth(405);
    auto l = col(&box, 25, 23);
    l->setSpacing(14);
    l->addWidget(label("Shared files", 21, fg, true));
    auto digits = label("—", 34, blue, true, true);
    digits->setAlignment(Qt::AlignCenter);
    l->addWidget(digits);
    auto status = label("Requesting a code from Team…", 14, muted);
    status->setAlignment(Qt::AlignCenter);
    l->addWidget(status);
    auto done = button("Close");
    l->addWidget(done);
    connect(done, &QPushButton::clicked, &box, &QDialog::accept);
    auto net = new QNetworkAccessManager(&box);
    auto r = directRequest(QString::fromLatin1(Sites::team) + "/_access/code");
    r.setRawHeader("Origin", Sites::team);
    r.setRawHeader("X-Joey-Code", "1");
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
    auto reply = net->post(r, QByteArray());
    auto started = QDateTime::currentMSecsSinceEpoch();
    auto timer = new QTimer(&box);
    timer->setInterval(200);
    connect(reply, &QNetworkReply::finished, &box, [=] {
        if (!success(reply)) {
            status->setText("Connect to JoeyRack and try again.");
            return;
        }
        auto data = QJsonDocument::fromJson(reply->read(512)).object();
        auto code = text(data, "code");
        int ttl = data["ttl"].toInt();
        if (!QRegularExpression("^[0-9]{6}$").match(code).hasMatch() || ttl < 1 || ttl > 30) {
            status->setText("Wait for the next code and try again.");
            return;
        }
        digits->setText(code);
        auto until = started + 1000 * ttl;
        auto tick = [=] {
            auto now = QDateTime::currentMSecsSinceEpoch();
            if (now >= until || now < started) {
                digits->clear();
                timer->stop();
                status->setText("Code expired");
            } else
                status->setText(QString("Single use · %1 seconds left").arg((until - now + 999) / 1000));
        };
        connect(timer, &QTimer::timeout, timer, tick);
        timer->start();
        tick();
    });
    box.exec();
    digits->clear();
}
void Window::connectivity() {
    newPage("check", "Connection");
    body->addWidget(label("Connection", 23, fg, true));
    auto surface1 = surface();
    auto group = col(surface1, 18, 15);
    group->setSpacing(14);
    auto add = [&](QString title, QString icon) {
        auto r = row();
        r->addWidget(image(icon, blue));
        r->addWidget(label(title, 15, fg, true), 1);
        auto status = label("Not checked", 14, muted);
        r->addWidget(status);
        group->addLayout(r);
        return status;
    };
    auto teamLine = add("Team access", "team");
    group->addWidget(rule());
    auto exitLine = add("Mullvad exit", "check");
    body->addWidget(surface1);
    auto actions1 = row();
    auto updated = label("", 13, muted);
    actions1->addWidget(updated, 1);
    auto check = button("Check now", "checkNow");
    actions1->addWidget(check);
    body->addLayout(actions1);
    body->addStretch();
    auto manager = new QNetworkAccessManager(surface1);
    connect(check, &QPushButton::clicked, manager, [=] {
        check->setEnabled(false);
        updated->clear();
        auto pending = std::make_shared<int>(2);
        for (auto line : {teamLine, exitLine}) {
            bool teamCheck = line == teamLine;
            if (teamCheck && !configured(Sites::team)) {
                line->setText("Not configured");
                --*pending;
                continue;
            }
            auto r = directRequest(teamCheck ? Sites::team : "https://am.i.mullvad.net/json");
            line->setText("Checking…");
            auto reply = manager->get(r);
            connect(reply, &QNetworkReply::finished, manager, [=] {
                auto bytes = reply->read(65536);
                QString text = "Not verified";
                if (success(reply)) {
                    if (teamCheck && bytes.contains("/_access/code"))
                        text = "Reachable";
                    else if (!teamCheck) {
                        auto exit = QJsonDocument::fromJson(bytes).object()["mullvad_exit_ip"];
                        if (exit.isBool())
                            text = exit.toBool() ? "Verified" : "Not using Mullvad";
                    }
                }
                line->setText(text);
                reply->deleteLater();
                if (--*pending == 0) {
                    check->setEnabled(true);
                    updated->setText("Checked at " + QTime::currentTime().toString("h:mm:ss AP"));
                }
            });
        }
    });
}

void Window::network(const Obj& d) {
    auto k = text(d, "kind");
    auto s = d["snapshot"].toObject();
    auto ports = s["ports"].toArray();
    auto n = Inventory::ports(k);
    if (!n) {
        if (ports.isEmpty()) {
            body->addWidget(label("Import a snapshot or add an SSH target in Edit.", 15, muted));
            body->addStretch();
            return;
        }
        auto head = row();
        head->addWidget(label("Ethernet", 18, fg, true));
        head->addStretch();
        head->addWidget(
            label(QString("%1 of %2 up").arg(count(ports, "link", "up")).arg(ports.size()), 14, muted));
        body->addLayout(head);
        auto group = surface();
        auto l = col(group, 17, 2);
        l->setSpacing(0);
        for (auto v : ports) {
            auto p = v.toObject();
            if (l->count())
                l->addWidget(rule());
            auto r = row(nullptr, 0, 17);
            r->addWidget(image("opn", p["link"] == "up" ? mint : muted));
            r->addWidget(label(safe(text(p, "name"), 25), 15, fg, true, true), 2);
            r->addWidget(label(speedLabel(text(p, "speed")), 14, muted), 2);
            r->addWidget(label(p["link"] == "down" ? "No carrier" : linkState(p), 14,
                               p["link"] == "up" ? mint : muted));
            r->itemAt(r->count() - 1)->widget()->setFixedWidth(95);
            qobject_cast<QLabel*>(r->itemAt(r->count() - 1)->widget())
                ->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            l->addLayout(r);
        }
        body->addWidget(group);
        body->addStretch();
        return;
    }
    auto top = row();
    top->addWidget(label("Ethernet ports", 17, fg, true));
    top->addStretch();
    top->addWidget(label("Link", 14, mint, true));
    top->addWidget(label("Power", 14, accent, true));
    body->addLayout(top);
    auto face = new Panel(n, ports, d["notes"].toObject());
    face->setFixedHeight(156);
    face->selection = currentPort;
    body->addWidget(face);
    auto r = row();
    auto left = col();
    left->setSpacing(5);
    auto name = label({}, 16, fg, true, true), state = label({}, 14, muted);
    left->addWidget(name);
    left->addWidget(state);
    r->addLayout(left, 1);
    auto mark = button("Label port", "editLabel");
    r->addWidget(mark);
    body->addLayout(r);
    face->choose = [=, this](int p) {
        currentPort = p;
        auto o = port(ports, p);
        auto note = d["notes"].toObject()[QString::number(p)].toString();
        name->setText("ge-0/0/" + QString::number(p) + (note.isEmpty() ? "" : "    " + safe(note, 27)));
        state->setText(o.isEmpty()
                           ? "No port reading yet"
                           : "Link: " + linkState(o) + "       PoE: " + friendly(text(o, "poe")) +
                                 (o["watts"].isDouble()
                                      ? "    " + QString::number(o["watts"].toDouble(), 'f', 1) + " W"
                                      : ""));
    };
    face->choose(currentPort);
    connect(mark, &QPushButton::clicked, this, [this, d] {
        bool ok = false;
        auto note = QInputDialog::getText(
            this, "Port label", "Local label for ge-0/0/" + QString::number(currentPort),
            QLineEdit::Normal, d["notes"].toObject()[QString::number(currentPort)].toString(), &ok);
        if (ok) {
            if (!inventory.label(selected, currentPort, note))
                problem("Use a label up to 48 characters.");
            else
                openDevice(selected);
        }
    });
    body->addSpacing(10);
    body->addWidget(rule());
    if (!ports.isEmpty()) {
        double watts = 0;
        int known = 0;
        for (auto v : ports) {
            auto p = v.toObject();
            if (p["watts"].isDouble()) {
                watts += p["watts"].toDouble();
                known++;
            }
        }
        body->addWidget(label("Power over Ethernet", 17, fg, true));
        bool total = s["draw"].isDouble();
        if (total)
            watts = s["draw"].toDouble();
        if (total || known)
            reading(body, total ? "Power in use" : "Power on reporting ports",
                    QString::number(watts, 'f', 1) + " W", accent);
        if (s["budget"].toDouble() > 0) {
            reading(body, "Available budget", QString::number(s["budget"].toDouble(), 'f', 1) + " W");
            if (total)
                meter(body, watts / s["budget"].toDouble(), accent);
        }
        int faults = count(ports, "poe", "fault");
        if (faults)
            reading(body, "Power faults", QString::number(faults), red);
        reading(body, "Links up", QString("%1 of %2").arg(count(ports, "link", "up")).arg(ports.size()));
    }
    auto notes = d["notes"].toObject();
    if (!notes.isEmpty()) {
        body->addSpacing(9);
        body->addWidget(label("Port labels", 17, fg, true));
        for (int i = 0; i < n; i++)
            if (notes.contains(QString::number(i))) {
                auto b = button(QString("ge-0/0/%1     %2")
                                    .arg(i)
                                    .arg(notes[QString::number(i)].toString().replace("&", "&&")));
                b->setProperty("nav", "yes");
                connect(b, &QPushButton::clicked, face, [face, i, this] {
                    face->pick(i);
                    scroll->ensureWidgetVisible(face);
                    face->setFocus();
                });
                body->addWidget(b);
            }
    }
    body->addStretch();
}
void Window::compute(const Obj& d) {
    auto s = d["snapshot"].toObject();
    auto nodes = s["nodes"].toArray(), guests = s["guests"].toArray(), pools = s["pools"].toArray();
    if (nodes.isEmpty()) {
        body->addWidget(label("Import a snapshot or add an SSH target in Edit.", 15, muted));
        body->addStretch();
        return;
    }
    auto quorum = s["quorate"];
    if (!text(s, "cluster").isEmpty() || quorum.isBool()) {
        auto r = row();
        r->addWidget(label("Cluster  " + safe(text(s, "cluster")), 16, fg, true));
        r->addStretch();
        r->addWidget(label(!quorum.isBool()  ? "Quorum unknown"
                           : quorum.toBool() ? "Quorate"
                                             : "No quorum",
                           14, quorum.isBool() && !quorum.toBool() ? red : muted, true));
        body->addLayout(r);
    }
    for (auto v : nodes) {
        auto n = v.toObject();
        auto title = row();
        title->addWidget(image("pve", fg, 21));
        title->addWidget(label(text(n, "name"), 17, fg, true));
        auto up = n["online"];
        bool online = up.toBool();
        if (n["cores"].isDouble())
            title->addWidget(label(QString("%1 cores").arg(n["cores"].toInt()), 14, muted));
        title->addStretch();
        QString status = !up.isBool() ? "Status unknown" : online ? "Online" : "Offline";
        if (online && n["uptime"].isDouble())
            status += " for " + duration(n["uptime"].toDouble());
        title->addWidget(label(status, 14, online ? mint : muted, true));
        body->addLayout(title);
        if (online) {
            auto usage = row();
            usage->setSpacing(28);
            auto cpu = col(), ram = col();
            usage->addLayout(cpu, 1);
            usage->addLayout(ram, 1);
            auto load = n["cpu"].toDouble(), total = n["maxmem"].toDouble(), used = n["mem"].toDouble();
            reading(cpu, "CPU", n["cpu"].isDouble() ? pct(load) : "—");
            reading(ram, "Memory", total > 0 ? dataSize(used) + " / " + dataSize(total) : "—");
            if (n["cpu"].isDouble())
                meter(cpu, load / 100, blue);
            if (total > 0)
                meter(ram, used / total, blue);
            body->addLayout(usage);
        }
        body->addSpacing(6);
    }
    body->addWidget(rule());
    records(guests, pools);
}
void Window::records(const QJsonArray& guests, const QJsonArray& pools) {
    auto tools = row();
    tools->setSpacing(4);
    auto g = button(QString("Guests  %1").arg(guests.size()), "guests"),
         p = button(QString("Storage  %1").arg(pools.size()), "storage");
    auto group = new QButtonGroup(g);
    for (auto b : {g, p}) {
        b->setCheckable(true);
        group->addButton(b);
        b->setProperty("tab", true);
        tools->addWidget(b);
    }
    g->setChecked(true);
    tools->addStretch();
    auto filter = new QLineEdit;
    filter->setObjectName("findGuest");
    filter->setClearButtonEnabled(true);
    filter->setMaximumWidth(245);
    filter->setMinimumWidth(187);
    filter->addAction(symbol("search", muted), QLineEdit::LeadingPosition);
    filter->setPlaceholderText("Search guests");
    tools->addWidget(filter);
    body->addLayout(tools);
    auto t = new QTableWidget;
    t->setObjectName("records");
    t->setColumnCount(4);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setShowGrid(false);
    t->setFrameShape(QFrame::NoFrame);
    t->setAlternatingRowColors(false);
    t->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    t->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(43);
    t->setIconSize({18, 18});
    auto head = t->horizontalHeader();
    head->setSectionsClickable(true);
    head->setHighlightSections(false);
    head->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    head->setSectionResizeMode(0, QHeaderView::Stretch);
    head->setFixedHeight(34);
    head->setFont(fontFor(13, true));
    t->setFont(fontFor(14));
    t->setMinimumHeight(215);
    t->setStyleSheet(
        R"(QTableWidget{background:#222226;outline:none;border:none;}QTableWidget::item{padding:0 9px;border-bottom:1px solid #353539;}QTableWidget::item:selected{background:#334969;color:white;}QTableWidget::item:hover:!selected{background:#303035;}QHeaderView::section{padding-left:9px;color:#babac1;border:none;border-bottom:1px solid #424247;background:#222226;})");
    body->addWidget(t, 1);
    auto blank = label({}, 15, muted);
    blank->setAlignment(Qt::AlignCenter);
    blank->setMinimumHeight(82);
    body->addWidget(blank);
    auto space = new QWidget;
    body->addWidget(space, 1);
    auto fill = [=] {
        bool poolsTab = p->isChecked();
        const auto& entries = poolsTab ? pools : guests;
        filter->setPlaceholderText(poolsTab ? "Search storage" : "Search guests");
        t->setSortingEnabled(false);
        t->setRowCount(0);
        t->setHorizontalHeaderLabels(poolsTab ? QStringList{"Storage", "Used / total", "Node", "State"}
                                              : QStringList{"Guest", "Type / ID", "Node", "State"});
        t->setColumnWidth(1, poolsTab ? 215 : 120);
        t->setColumnWidth(2, 112);
        t->setColumnWidth(3, 122);
        for (auto v : entries) {
            auto obj = v.toObject();
            auto state = text(obj, "state");
            auto title = text(obj, "name");
            auto node = text(obj, "node");
            auto type = text(obj, "type");
            auto info =
                poolsTab
                    ? dataSize(obj["used"].toDouble()) + " / " + dataSize(obj["total"].toDouble())
                    : QString(type == "lxc" ? "LXC  " : "VM  ") + QString::number(obj["id"].toInt());
            QStringList cells{title.isEmpty() ? "Unnamed guest" : title, info, node, friendly(state)};
            if (!cells.join(' ').contains(filter->text().trimmed(), Qt::CaseInsensitive))
                continue;
            int r = t->rowCount();
            t->insertRow(r);
            for (int j = 0; j < 4; j++) {
                auto cell = new QTableWidgetItem(cells[j]);
                cell->setToolTip(cells[j].toHtmlEscaped());
                cell->setData(Qt::UserRole, obj);
                cell->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
                if (!j) {
                    cell->setIcon(symbol(poolsTab ? "disk" : type, blue));
                    cell->setFont(fontFor(14, true));
                } else if (j == 3)
                    cell->setForeground(
                        QColor(state == "running" || state == "available" ? mint : muted));
                else
                    cell->setForeground(QColor("#d0d0d7"));
                t->setItem(r, j, cell);
            }
        }
        bool empty = !t->rowCount();
        blank->setText(entries.isEmpty() ? (poolsTab ? "No storage reported." : "No guests reported.")
                                         : "No matches.");
        blank->setVisible(empty);
        space->setVisible(empty);
        t->setVisible(!empty);
        if (head->sortIndicatorSection() < 0)
            head->setSortIndicator(0, Qt::AscendingOrder);
        t->setSortingEnabled(true);
    };
    connect(t, &QTableWidget::cellActivated, t, [this, t, p](int r, int c) {
        if (auto cell = t->item(r, c))
            details(cell->data(Qt::UserRole).toJsonObject(), p->isChecked());
    });
    head->setSortIndicator(0, Qt::AscendingOrder);
    connect(filter, &QLineEdit::textChanged, t, fill);
    for (auto tab : {g, p})
        connect(tab, &QPushButton::clicked, t, [=] {
            filter->clear();
            fill();
        });
    fill();
}
void Window::editDevice(QString id) {
    Obj item = inventory.get(id);
    bool add = id.isEmpty();
    QDialog box(this);
    box.setWindowTitle(add ? "Add device" : "Edit device");
    box.setMinimumWidth(452);
    auto l = col(&box, 24, 24);
    l->setSpacing(13);
    l->addWidget(label(box.windowTitle(), 23, fg, true));
    auto kind = new QComboBox;
    kind->setObjectName("kind");
    for (auto k : Inventory::kinds())
        kind->addItem(Inventory::ports(k) ? "Juniper  ·  " + Inventory::type(k) + "  ·  PoE+"
                      : k == "opn"        ? "OPNsense  ·  Router"
                                          : "Proxmox VE  ·  Node or cluster",
                      k);
    if (!add) {
        kind->setCurrentIndex(kind->findData(item["kind"].toString()));
        kind->setEnabled(false);
    }
    l->addWidget(kind);
    auto name = new QLineEdit(text(item, "title"));
    name->setObjectName("name");
    name->setPlaceholderText("Device name");
    name->setMaxLength(60);
    l->addWidget(name);
    auto host = new QLineEdit(text(item, "host"));
    host->setPlaceholderText("SSH alias or hostname (optional)");
    host->setMaxLength(253);
    l->addWidget(host);
    auto hint = label("No SSH connection yet? Leave this blank and import a snapshot later.", 13, muted);
    hint->setWordWrap(true);
    l->addWidget(hint);
    auto result = label({}, 13, red);
    result->setWordWrap(true);
    l->addWidget(result);
    auto foot = row();
    l->addLayout(foot);
    if (!add) {
        auto del = button("Remove");
        foot->addWidget(del);
        connect(del, &QPushButton::clicked, &box, [&, this] {
            if (QMessageBox::question(
                    &box, "Remove device",
                    "Remove this local entry and its labels? The device is not changed.",
                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
                if (inventory.remove(id)) {
                    box.accept();
                    openDevice();
                } else
                    result->setText(inventory.error);
            }
        });
    }
    foot->addStretch();
    auto cancel = button("Cancel");
    auto save = button(add ? "Add device" : "Save", "save");
    foot->addWidget(cancel);
    foot->addWidget(save);
    save->setDefault(true);
    connect(cancel, &QPushButton::clicked, &box, &QDialog::reject);
    connect(save, &QPushButton::clicked, &box, [&, this] {
        auto target = host->text().trimmed();
        if (!add && target != item["host"].toString() && item.contains("snapshot") &&
            QMessageBox::question(
                &box, "Change source", "Changing the SSH target clears the previous snapshot. Continue?",
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        if (add)
            id = inventory.add(kind->currentData().toString(), name->text(), target);
        else if (!inventory.edit(id, name->text(), target)) {
            result->setText(inventory.error);
            return;
        }
        if (id.isEmpty()) {
            result->setText(inventory.error);
            return;
        }
        box.accept();
        openDevice(id);
    });
    name->setFocus();
    box.exec();
}
void Window::importSnapshot(QString id) {
    auto path = QFileDialog::getOpenFileName(this, "Import normalized snapshot", {},
                                             "JoeyRack snapshot (*.json)");
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4000000) {
        problem("Select a valid snapshot smaller than 4 MB.");
        return;
    }
    auto data = QJsonDocument::fromJson(file.readAll()).object();
    if (!inventory.capture(id, data)) {
        problem(inventory.error);
        return;
    }
    openDevice(id);
}
void Window::refresh(QString id) {
    if (busy)
        return;
    auto d = inventory.get(id);
    QString h = text(d, "host"), kind = text(d, "kind");
    if (h.isEmpty() || !Inventory::validHost(h))
        return;
    auto python = QStandardPaths::findExecutable("python3");
    if (python.isEmpty())
        python = QStandardPaths::findExecutable("python");
    auto collector = QCoreApplication::applicationDirPath() + "/collect.py";
    if (python.isEmpty() || !QFileInfo::exists(collector)) {
        problem(
            "Refresh needs Python 3 and the bundled collector. Your saved snapshot has not changed.");
        return;
    }
    busy = true;
    openDevice(id);
    auto p = new QProcess(this);
    auto stop = new QTimer(p);
    stop->setSingleShot(true);
    connect(stop, &QTimer::timeout, p, &QProcess::kill);
    stop->start(45000);
    auto finish = [=, this](bool ok) {
        if (p->property("handled").toBool())
            return;
        p->setProperty("handled", true);
        stop->stop();
        busy = false;
        auto output = p->readAllStandardOutput();
        p->deleteLater();
        bool same = inventory.get(id)["host"] == h;
        bool saved = same && ok && output.size() < 4000000 &&
                     inventory.capture(id, QJsonDocument::fromJson(output).object());
        if (selected == id || selected.isEmpty())
            openDevice(selected);
        if (!saved && same)
            problem("No usable snapshot. Check your trusted SSH alias and read permissions. The "
                    "previous reading is unchanged.");
    };
    connect(p, &QProcess::finished, this, [=](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0);
    });
    connect(p, &QProcess::errorOccurred, this, [=](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(false);
    });
    p->start(python, {"-I", "-B", collector, kind, h});
}