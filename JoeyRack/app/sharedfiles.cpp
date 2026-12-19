#include "sharedfiles.h"
#include <QtNetwork>
#include <QtWidgets>
#include <algorithm>
#include <memory>

namespace {
constexpr qint64 blockSize = 8LL << 20;
constexpr qint64 uploadLimit = 20LL << 30;
constexpr qint64 listingLimit = 8LL << 20;

QUrl checkedOrigin(QUrl url) {
    if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty() || url.port() == 0 ||
        url.authority().contains('@') || url.hasQuery() || url.hasFragment() ||
        (!url.path().isEmpty() && url.path(QUrl::FullyEncoded) != "/"))
        return {};
    url.setPath({});
    if (url.port() == 443)
        url.setPort(-1);
    return url;
}

bool validName(const QString& name) {
    static const QRegularExpression unsafe(R"([/\\\x00-\x1f\x7f\x{202a}-\x{202e}\x{2066}-\x{2069}])");
    return !name.isEmpty() && name != "." && name != ".." && !name.contains(unsafe);
}

// Never let a remote name supply a directory, device, stream or file-dialog pattern.
QString saveSuggestion(const QString& name) {
    static const QRegularExpression unsafe(R"([<>:"|?*]|[. ]$|^(?:con|prn|aux|nul|com\d|lpt\d)(?:\.|$))",
                                           QRegularExpression::CaseInsensitiveOption);
    const QString leaf = validName(name) && !name.contains(unsafe) ? name : QString("download");
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation))
        .absoluteFilePath(leaf);
}

class SessionJar final : public QNetworkCookieJar {
  public:
    void clear() { setAllCookies({}); }
    // Automatic saving is disabled. Only a successful login or acknowledged part can set a session.
    bool accept(QNetworkReply* reply) {
        const auto cookies =
            reply->header(QNetworkRequest::SetCookieHeader).value<QList<QNetworkCookie>>();
        for (const auto& c : cookies) {
            if (c.name() == "__Host-JoeyShared" && c.isSecure() && c.isHttpOnly() && c.path() == "/" &&
                c.domain().isEmpty() && !c.value().isEmpty()) {
                return setCookiesFromUrl({c}, reply->url()) && !cookiesForUrl(reply->url()).isEmpty();
            }
        }
        return false;
    }
};

struct Entry {
    QString name;
    bool folder;
    qint64 size;
};

bool parseListing(const QByteArray& body, QList<Entry>& result) {
    if (body.trimmed() == "null")
        return true;
    const auto document = QJsonDocument::fromJson(body);
    if (!document.isArray())
        return false;
    for (const auto value : document.array()) {
        const auto item = value.toObject();
        const QString name = item["name"].toString();
        const bool folder = item["dir"].toBool();
        const qint64 size = item["size"].toInteger(-1);
        if (!validName(name) || (item.contains("dir") && !item["dir"].isBool()) || (!folder && size < 0))
            continue;
        result.append(Entry{name, folder, size});
    }
    QCollator order;
    order.setNumericMode(true);
    std::sort(result.begin(), result.end(), [&order](const Entry& a, const Entry& b) {
        return a.folder != b.folder ? a.folder : order.compare(a.name, b.name) < 0;
    });
    return true;
}

struct Upload {
    QFile file;
    QByteArray id, block, digest;
    qint64 total = 0, offset = 0;
    int attempt = 0;
    bool multipart() const { return total > blockSize; }
    bool final() const { return offset + block.size() == total; }
    bool prepare() {
        const auto count = std::min(blockSize, total - offset);
        block = file.read(count);
        if (file.error() != QFileDevice::NoError || block.size() != count || file.size() != total)
            return false;
        if (multipart()) {
            if (offset == 0) {
                quint32 random[4];
                QRandomGenerator::system()->fillRange(random);
                id = QByteArray(reinterpret_cast<const char*>(random), sizeof random).toHex();
            }
            digest = QCryptographicHash::hash(block, QCryptographicHash::Sha256).toHex();
        }
        attempt = 0;
        return true;
    }
    void headers(QNetworkRequest& request) const {
        if (!multipart())
            return;
        request.setRawHeader("X-Transfer", id);
        request.setRawHeader("X-Offset", QByteArray::number(offset));
        request.setRawHeader("X-Total", QByteArray::number(total));
        request.setRawHeader("X-Digest", digest);
    }
};

bool retryable(int status) {
    return status == 0 || status == 408 || status == 422 || status == 429 ||
           (status >= 500 && status != 507);
}

QPixmap artwork(bool folder, int size, bool locked = false) {
    QPixmap image(size * 2, size * 2);
    image.fill(Qt::transparent);
    image.setDevicePixelRatio(2);
    QPainter pen(&image);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.scale(size / 24., size / 24.);
    pen.setPen(
        QPen(QColor("#85baff"), locked ? 1.25 : 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (folder) {
        pen.drawPolygon(QPolygonF{{2, 5}, {9, 5}, {11, 7}, {22, 7}, {22, 19}, {2, 19}});
        pen.drawLine(2, 10, 22, 10);
    } else {
        pen.drawPolygon(QPolygonF{{5, 2}, {14, 2}, {19, 7}, {19, 22}, {5, 22}});
        pen.drawPolyline(QPolygonF{{14, 2}, {14, 7}, {19, 7}});
        pen.drawLine(9, 12, 15, 12);
        pen.drawLine(9, 16, 13, 16);
    }
    if (locked) {
        pen.setBrush(QColor("#222226"));
        pen.drawRoundedRect(QRectF(16, 12, 5, 7), 2.5, 2.5);
        pen.drawRoundedRect(QRectF(14, 15, 9, 7), 1.4, 1.4);
        pen.drawLine(QPointF(18.5, 18), QPointF(18.5, 19));
    }
    return image;
}

QLabel* label(const QString& text, const QString& name = {}) {
    auto* result = new QLabel;
    result->setObjectName(name);
    result->setTextFormat(Qt::PlainText);
    result->setText(text);
    return result;
}

QPushButton* button(const QString& text, const QString& name = {}) {
    auto* result = new QPushButton(text);
    result->setObjectName(name);
    result->setAutoDefault(false);
    result->setCursor(Qt::PointingHandCursor);
    return result;
}

// One active operation per page. Navigation in the parent stack does not destroy a transfer.
class SharedPage final : public QStackedWidget {
    enum Action { Idle, Login, Logout, List, Download, Send };
    const QUrl origin;
    QNetworkAccessManager* network;
    SessionJar* jar = new SessionJar;
    QNetworkReply* reply = nullptr;
    QTimer retry;
    Action action = Idle;
    QByteArray listing;
    QStringList folder;
    QString notice, transferName;
    bool loaded = false;
    std::unique_ptr<Upload> upload;
    std::unique_ptr<QSaveFile> output;
    qint64 expected = 0, written = 0;

    QWidget *login = new QWidget, *browser = new QWidget;
    QLineEdit* code = new QLineEdit;
    QPushButton *signIn = button("Sign In", "sharedSignIn"),
                *signOut = button("Sign Out", "sharedSignOut"), *up = button("Up"),
                *refresh = button("Refresh"), *pick = button("Upload…", "sharedUpload"),
                *open = button("Download…"), *cancel = button("Cancel", "sharedCancel");
    QLabel *loginMessage = label({}, "sharedMessage"), *status = label({}, "sharedMessage"),
           *path = label({}, "sharedPath");
    QTreeWidget* files = new QTreeWidget;
    QProgressBar* progress = new QProgressBar;

  public:
    SharedPage(const QUrl& url, QWidget* parent, QNetworkAccessManager* manager)
        : QStackedWidget(parent), origin(checkedOrigin(url)), network(manager) {
        network->setParent(this);
        network->setCookieJar(jar);
        retry.setSingleShot(true);
        connect(&retry, &QTimer::timeout, this, &SharedPage::sendBlock);
        setObjectName("sharedFiles");
        setStyleSheet(R"(
            #sharedFiles {background:#222226; border:0;}
            #sharedFiles QWidget {font:15px "Adwaita Sans"; color:#fafafa;}
            #sharedFiles #sharedTitle {font-size:24px; font-weight:700;}
            #sharedFiles #sharedMessage, #sharedFiles #sharedHost {color:#b1b0b4;}
            #sharedFiles QFrame#sharedCard, #sharedFiles QTreeWidget {background:#363639; border:0; border-radius:13px;}
            #sharedFiles QPushButton, #sharedFiles QLineEdit {background:#414145; padding:7px 13px; border:1px solid transparent; border-radius:9px; min-height:20px;}
            #sharedFiles QLineEdit {background:#26262a;}
            #sharedFiles QPushButton:hover {background:#505054;}
            #sharedFiles QPushButton:pressed {background:#58585c;}
            #sharedFiles QPushButton:disabled {color:#a3a3a7; background:#39393d;}
            #sharedFiles QPushButton#sharedSignIn:enabled, #sharedFiles QPushButton#sharedUpload:enabled {background:#85baff; color:#182b43; font-weight:600;}
            #sharedFiles QPushButton#sharedSignIn:hover:enabled, #sharedFiles QPushButton#sharedUpload:hover:enabled {background:#a2ccff;}
            #sharedFiles QPushButton:focus, #sharedFiles QLineEdit:focus {border:1px solid #85baff;}
            #sharedFiles QTreeWidget::item {padding:10px 8px; border-bottom:1px solid #454549;}
            #sharedFiles QTreeWidget::item:hover {background:#424246;}
            #sharedFiles QTreeWidget::item:selected {background:#365177; color:#fafafa;}
            #sharedFiles QHeaderView::section {border:0; padding:10px; color:#b1b0b4; background:#303034;}
            #sharedFiles QProgressBar {background:#45454a; border:none; border-radius:3px;}
            #sharedFiles QProgressBar::chunk {background:#85baff; border-radius:3px;}
        )");
        buildLogin();
        buildBrowser();
        addWidget(login);
        addWidget(browser);
        finish(origin.isEmpty() ? "A valid HTTPS origin is required." : "");
    }
    ~SharedPage() override { stop(); }

  private:
    void buildLogin() {
        auto* column = new QVBoxLayout(login);
        column->setSpacing(12);
        column->addStretch();
        auto* icon = label({});
        icon->setPixmap(artwork(true, 64, true));
        column->addWidget(icon, 0, Qt::AlignHCenter);
        column->addWidget(label("Shared Files", "sharedTitle"), 0, Qt::AlignHCenter);
        auto* host = label(origin.authority(QUrl::FullyEncoded), "sharedHost");
        host->setMaximumWidth(450);
        host->setWordWrap(true);
        column->addWidget(host, 0, Qt::AlignHCenter);
        column->addSpacing(10);
        auto* card = new QFrame;
        card->setObjectName("sharedCard");
        card->setFixedWidth(410);
        auto* form = new QVBoxLayout(card);
        form->setContentsMargins(20, 18, 20, 20);
        form->setSpacing(12);
        form->addWidget(label("Enter your six-digit one-time code."));
        auto* row = new QHBoxLayout;
        code->setObjectName("sharedCode");
        code->setAccessibleName("Six-digit one-time code");
        code->setPlaceholderText("One-time code");
        code->setEchoMode(QLineEdit::Password);
        code->setInputMethodHints(Qt::ImhDigitsOnly | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
        code->setMaxLength(6);
        code->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]{6}"), code));
        row->addWidget(code, 1);
        row->addWidget(signIn);
        form->addLayout(row);
        connect(code, &QLineEdit::returnPressed, signIn, &QPushButton::click);
        column->addWidget(card, 0, Qt::AlignHCenter);
        loginMessage->setAlignment(Qt::AlignCenter);
        loginMessage->setWordWrap(true);
        column->addWidget(loginMessage);
        column->addStretch();
        connect(code, &QLineEdit::textChanged, this, &SharedPage::controls);
        connect(signIn, &QPushButton::clicked, this, [this] {
            if (!signIn->isEnabled())
                return;
            const auto formData = "code=" + code->text().toLatin1();
            code->setText({}); // Reset undo history as well as the visible text.
            loginMessage->setText("Signing in…");
            request(Login, "/login", formData);
        });
    }

    void buildBrowser() {
        auto* column = new QVBoxLayout(browser);
        column->setContentsMargins(26, 22, 26, 20);
        column->setSpacing(14);
        auto* title = new QHBoxLayout;
        auto* icon = label({});
        icon->setPixmap(artwork(true, 30));
        title->addWidget(icon);
        title->addWidget(label("Shared Files", "sharedTitle"), 1);
        title->addWidget(signOut);
        column->addLayout(title);
        auto* toolbar = new QHBoxLayout;
        toolbar->addWidget(up);
        path->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        path->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        toolbar->addWidget(path, 1);
        toolbar->addSpacing(6);
        toolbar->addWidget(refresh);
        toolbar->addWidget(pick);
        column->addLayout(toolbar);
        files->setObjectName("sharedList");
        files->setHeaderLabels({"Name", "Size"});
        files->header()->setStretchLastSection(false);
        files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        files->header()->setSectionResizeMode(1, QHeaderView::Fixed);
        files->setColumnWidth(1, 124);
        files->setRootIsDecorated(false);
        files->setUniformRowHeights(true);
        files->setIconSize(QSize(22, 22));
        files->setTextElideMode(Qt::ElideMiddle);
        column->addWidget(files, 1);
        progress->setTextVisible(false);
        progress->setFixedHeight(6);
        progress->setRange(0, 1000);
        column->addWidget(progress);
        auto* footer = new QHBoxLayout;
        status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        status->setWordWrap(true);
        footer->addWidget(status, 1);
        footer->addWidget(open);
        footer->addWidget(cancel);
        column->addLayout(footer);
        connect(files, &QTreeWidget::itemSelectionChanged, this, &SharedPage::controls);
        connect(files, &QTreeWidget::itemActivated, this, &SharedPage::activate);
        connect(open, &QPushButton::clicked, this, [this] { activate(files->currentItem()); });
        connect(up, &QPushButton::clicked, this, [this] {
            folder.removeLast();
            browse();
        });
        connect(refresh, &QPushButton::clicked, this, [this] { browse(); });
        connect(pick, &QPushButton::clicked, this, &SharedPage::chooseUpload);
        connect(cancel, &QPushButton::clicked, this, [this] { finish("Transfer canceled."); });
        connect(signOut, &QPushButton::clicked, this, [this] {
            stop();
            clearBrowser();
            loginMessage->setText("Signing out…");
            request(Logout, "/logout");
            jar->clear();
        });
    }

    void controls() {
        const bool idle = action == Idle;
        const bool transfer = action == Send || action == Download;
        code->setEnabled(currentWidget() == login && idle && !origin.isEmpty());
        signIn->setEnabled(code->isEnabled() && code->hasAcceptableInput());
        files->setEnabled(idle && loaded);
        pick->setEnabled(idle && loaded);
        refresh->setEnabled(currentWidget() == browser && idle);
        signOut->setEnabled(currentWidget() == browser);
        up->setEnabled(idle && !folder.isEmpty());
        progress->setVisible(transfer);
        cancel->setVisible(transfer);
        auto* item = files->currentItem();
        open->setVisible(files->isEnabled() && item && item->isSelected());
        if (item)
            open->setText(item->data(0, Qt::UserRole).toBool() ? "Open Folder" : "Download…");
    }

    void stop() {
        retry.stop();
        if (reply) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
            reply = nullptr;
        }
        if (output)
            output->cancelWriting();
        output.reset();
        upload.reset();
        listing.clear();
        transferName.clear();
        notice.clear();
        action = Idle;
    }

    void finish(const QString& message) {
        stop();
        (currentWidget() == login ? loginMessage : status)->setText(message);
        controls();
    }
    void clearBrowser() {
        setCurrentWidget(login);
        loaded = false;
        files->clear();
        folder.clear();
        path->clear();
        status->clear();
        code->setText({});
    }
    void signedOut(const QString& message) {
        jar->clear();
        clearBrowser();
        finish(message);
    }

    void browse(const QString& message = {}) {
        notice = message;
        loaded = false;
        files->clear();
        path->setText((QStringList{"Shared"} + folder).join(" / "));
        status->setText("Loading folder…");
        request(List, "/list");
    }
    void showListing() {
        QList<Entry> entries;
        if (!parseListing(listing, entries))
            return finish("Invalid folder listing. Try Refresh.");
        const QIcon dirIcon(artwork(true, 22)), fileIcon(artwork(false, 22));
        for (const auto& entry : entries) {
            auto* item = new QTreeWidgetItem(files);
            item->setText(0, entry.name);
            item->setIcon(0, entry.folder ? dirIcon : fileIcon);
            item->setData(0, Qt::UserRole, entry.folder);
            item->setData(1, Qt::UserRole, entry.size);
            item->setText(1, entry.folder ? QString("Folder") : QLocale().formattedDataSize(entry.size));
            item->setForeground(1, QBrush(QColor("#b1b0b4")));
        }
        loaded = true;
        const QString summary =
            entries.isEmpty() ? "This folder is empty." : "Select a folder or file to open it.";
        finish(notice.isEmpty() ? summary : QString(notice));
    }

    void activate(QTreeWidgetItem* item) {
        if (!item || !loaded || action != Idle)
            return;
        const auto name = item->text(0);
        if (item->data(0, Qt::UserRole).toBool()) {
            folder.append(name);
            return browse();
        }
        expected = item->data(1, Qt::UserRole).toLongLong();
        const QString destination =
            QFileDialog::getSaveFileName(this, "Save Shared File", saveSuggestion(name));
        if (destination.isEmpty())
            return;
        output = std::make_unique<QSaveFile>(destination);
        output->setDirectWriteFallback(false);
        if (!output->open(QIODevice::WriteOnly)) {
            output.reset();
            return finish("Could not open the destination. Choose a different location.");
        }
        transferName = name;
        written = 0;
        updateProgress(0, expected, "Downloading");
        request(Download, "/download");
    }

    void chooseUpload() {
        const QString source = QFileDialog::getOpenFileName(this, "Upload a New File");
        if (source.isEmpty())
            return;
        const QFileInfo info(source);
        transferName = info.fileName();
        if (!validName(transferName) || !info.isFile())
            return finish("Choose a regular file with a valid name.");
        if (!files->findItems(transferName, Qt::MatchExactly | Qt::MatchCaseSensitive).isEmpty())
            return finish("That name already exists. Rename the file before uploading.");
        upload = std::make_unique<Upload>();
        upload->file.setFileName(source);
        if (!upload->file.open(QIODevice::ReadOnly) || upload->file.isSequential())
            return finish("Could not read this file.");
        upload->total = upload->file.size();
        if (upload->total < 0 || upload->total > uploadLimit)
            return finish("Choose a file no larger than 20 GiB.");
        nextBlock();
    }
    void nextBlock() {
        if (!upload->prepare())
            return finish("The file changed or could not be read. Try again.");
        sendBlock();
    }
    void sendBlock() {
        ++upload->attempt;
        updateProgress(upload->offset, upload->total, "Uploading");
        request(Send, upload->multipart() ? "/part" : "/upload", upload->block);
    }
    void updateProgress(qint64 bytes, qint64 total, const QString& verb) {
        const int value = total > 0 ? int(1000.0 * bytes / total) : 0;
        progress->setValue(value);
        status->setText(verb + " · " + QString::number(value / 10) + "% · " +
                        status->fontMetrics().elidedText(transferName, Qt::ElideMiddle, 260));
    }

    void request(Action op, const QString& endpoint, const QByteArray& data = {}) {
        if (origin.isEmpty())
            return signedOut("A valid HTTPS origin is required.");
        QUrl url = origin;
        url.setPath(endpoint);
        if (op == List || op == Download || op == Send) {
            auto parts = folder;
            if (op != List)
                parts.append(transferName);
            // Go's ParseQuery treats raw '+' as space. Encode the entire relative path as one value.
            const QByteArray query =
                (op == List ? "dir=" : "path=") + QUrl::toPercentEncoding(parts.join('/'));
            if (query.size() > 4096)
                return finish("This path is too long for Shared Files.");
            url.setQuery(QString::fromLatin1(query), QUrl::StrictMode);
        }
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
        req.setTransferTimeout(op == Send ? 270000 : op == Download ? 90000 : 30000);
        auto tls = req.sslConfiguration();
        tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
        req.setSslConfiguration(tls);
        req.setRawHeader("Accept-Encoding", "identity");
        action = op;
        controls();
        if (op == List || op == Download) {
            reply = network->get(req);
        } else {
            req.setRawHeader("Origin", origin.toEncoded());
            req.setHeader(QNetworkRequest::ContentLengthHeader, qint64(data.size()));
            req.setRawHeader("Content-Type", op == Send ? "application/octet-stream"
                                                        : "application/x-www-form-urlencoded");
            if (op == Send)
                upload->headers(req);
            reply = network->post(req, data);
        }
        reply->setReadBufferSize(256 * 1024);
        connect(reply, &QNetworkReply::sslErrors, this,
                [this] { signedOut("Could not verify the secure connection."); });
        connect(reply, &QNetworkReply::readyRead, this, &SharedPage::drain);
        connect(reply, &QNetworkReply::finished, this, &SharedPage::completed);
        if (op == Send)
            connect(reply, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64) {
                updateProgress(upload->offset + sent, upload->total, "Uploading");
            });
    }

    int httpStatus() const { return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(); }
    void drain() {
        const int http = httpStatus();
        while (reply->bytesAvailable() > 0) {
            const auto bytes = reply->read(128 * 1024);
            if (bytes.isEmpty())
                break;
            if (http != 200)
                continue;
            if (action == List) {
                if (listing.size() + bytes.size() > listingLimit)
                    return finish("Folder listing is too large.");
                listing.append(bytes);
            } else if (action == Download) {
                if (bytes.size() > expected - written)
                    return finish("The file size changed. Refresh and try again.");
                if (output->write(bytes) != bytes.size())
                    return finish("Cannot write the file. Check available disk space.");
                written += bytes.size();
                updateProgress(written, expected, "Downloading");
            }
        }
    }

    void completed() {
        drain();
        if (!reply)
            return;
        const int http = httpStatus();
        auto* done = reply;
        reply = nullptr;
        done->disconnect(this);
        done->deleteLater();
        const auto error = done->error();
        const bool ok = error == QNetworkReply::NoError;
        if (http == 401)
            return signedOut(action == Login ? "Invalid or expired code. Try again."
                                             : "Session expired. Sign in again.");
        if (error == QNetworkReply::SslHandshakeFailedError)
            return signedOut("Could not verify the secure connection.");
        if (action == Login || action == Logout) {
            const bool redirected = ok && http == 303 && done->rawHeader("Location") == "/";
            if (action == Logout)
                return signedOut(redirected ? "Signed out."
                                            : "Signed out locally. Server sign-out was not confirmed.");
            if (!redirected || !jar->accept(done))
                return signedOut("Could not sign in. Check the connection and try again.");
            setCurrentWidget(browser);
            return browse();
        }
        if (action == List) {
            if (!ok || http != 200)
                return finish("Could not load this folder. Try Refresh.");
            return showListing();
        }
        if (action == Download) {
            if (!ok || http != 200 || written != expected)
                return finish("Download incomplete. Refresh and try again.");
            const bool saved = output->commit();
            output.reset();
            return finish(saved ? "Download saved." : "Could not save the download.");
        }
        if (action == Send) {
            const bool interrupted = !ok && http >= 200 && http < 300;
            if (upload->multipart() && (retryable(http) || interrupted) && upload->attempt < 5) {
                status->setText("Upload interrupted. Retrying…");
                retry.start(750 << (upload->attempt - 1));
                return;
            }
            if (http == 409)
                return finish("Upload conflict. Refresh and check the name before trying again.");
            if (http == 413)
                return finish("File too large. The limit is 20 GiB.");
            if (http == 507)
                return finish("Not enough space in Shared Files.");
            const bool accepted = upload->multipart() ? http == (upload->final() ? 201 : 202)
                                                      : (http >= 200 && http < 300);
            if (!ok || !accepted)
                return finish("Upload failed. Refresh and try again.");
            if (upload->multipart())
                jar->accept(done);
            if (!upload->final()) {
                upload->offset += upload->block.size();
                return nextBlock();
            }
            stop();
            browse("Upload complete.");
        }
    }
};
} // namespace

QWidget* sharedFilesPage(const QUrl& origin, QWidget* parent) {
    return new SharedPage(origin, parent, new QNetworkAccessManager);
}
