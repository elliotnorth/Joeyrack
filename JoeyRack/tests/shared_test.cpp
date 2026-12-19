// Standalone test target: link Widgets, Network and Test; don't compile sharedfiles.cpp twice.
#ifndef Q_MOC_RUN
#include "../app/sharedfiles.cpp"
#endif
#include <QtTest>

namespace {
// No transport: record every request, even unexpected ones, without resolving a host.
class OfflineReply final : public QNetworkReply {
  public:
    OfflineReply(const QNetworkRequest& request, QObject* parent) : QNetworkReply(parent) {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly);
    }
    void abort() override {
        setError(OperationCanceledError, {});
        setFinished(true);
        emit finished();
    }
    void respond(int status, const QByteArray& payload = {}) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (status == 303) {
            setRawHeader("Location", "/");
            setRawHeader("Set-Cookie",
                         "__Host-JoeyShared=fixture; Path=/; Secure; HttpOnly; SameSite=Strict");
        }
        body.setData(payload);
        body.open(QIODevice::ReadOnly);
        emit readyRead();
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override {
        return body.bytesAvailable() + QNetworkReply::bytesAvailable();
    }

  private:
    QBuffer body;
    qint64 readData(char* bytes, qint64 count) override { return body.read(bytes, count); }
};
class OfflineNetwork final : public QNetworkAccessManager {
  public:
    int requests = 0;
    OfflineReply* last = nullptr;
    QByteArray data;
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice* source) override {
        ++requests;
        data = source ? source->readAll() : QByteArray();
        last = new OfflineReply(request, this);
        return last;
    }
};
} // namespace

class SharedTest : public QObject {
    Q_OBJECT
  private slots:
    void rejectUnsafeOrigins() {
        for (const auto* url : {"http://example.invalid", "https://user@example.invalid", "https://",
                                "https://example.invalid/folder", "https://example.invalid/?a=b",
                                "https://example.invalid/#fragment"}) {
            auto* network = new OfflineNetwork;
            SharedPage page(QUrl(url), nullptr, network);
            page.findChild<QLineEdit*>("sharedCode")->setText("000000");
            page.findChild<QPushButton*>("sharedSignIn")->click();
            QCOMPARE(network->requests, 0);
        }
    }
    void rejectUnexpectedLoginResponses() {
        auto* network = new OfflineNetwork;
        SharedPage page(QUrl("https://example.invalid"), nullptr, network);
        auto* code = page.findChild<QLineEdit*>("sharedCode");
        auto* login = page.findChild<QPushButton*>("sharedSignIn");
        for (int http : {200, 302, 401}) {
            code->setText("000000");
            login->click();
            const int requests = network->requests;
            network->last->respond(http);
            QCOMPARE(network->requests, requests);
            QVERIFY(code->isEnabled());
            QVERIFY(!login->isEnabled());
        }
    }
    void signOutDuringList() {
        auto* network = new OfflineNetwork;
        SharedPage page(QUrl("https://example.invalid/"), nullptr, network);
        page.findChild<QLineEdit*>("sharedCode")->setText("000000");
        page.findChild<QPushButton*>("sharedSignIn")->click();
        network->last->respond(303);
        auto* pending = network->last;
        QVERIFY(!network->cookieJar()->cookiesForUrl(pending->url()).isEmpty());
        page.findChild<QPushButton*>("sharedSignOut")->click();
        QCOMPARE(pending->error(), QNetworkReply::OperationCanceledError);
        QCOMPARE(network->last->url().path(), QString("/logout"));
        QVERIFY(network->cookieJar()->cookiesForUrl(pending->url()).isEmpty());
        network->last->respond(503);
        QVERIFY(page.findChild<QLineEdit*>("sharedCode")->isEnabled());
    }
    void partContract() {
        QTemporaryDir dir;
        Upload upload;
        upload.file.setFileName(dir.filePath("fixture"));
        QVERIFY(upload.file.open(QIODevice::ReadWrite));
        const QByteArray first(blockSize, 'x');
        QCOMPARE(upload.file.write(first), blockSize);
        QCOMPARE(upload.file.write("abc"), qint64(3));
        QVERIFY(upload.file.seek(0));
        upload.total = upload.file.size();
        QVERIFY(upload.prepare());
        QCOMPARE(upload.block, first);
        QVERIFY(!upload.final());
        QNetworkRequest a;
        upload.headers(a);
        QCOMPARE(a.rawHeader("X-Transfer").size(), 32);
        QCOMPARE(a.rawHeader("X-Offset"), QByteArray("0"));
        QCOMPARE(a.rawHeader("X-Total"), QByteArray::number(upload.total));
        QCOMPARE(a.rawHeader("X-Digest"),
                 QCryptographicHash::hash(first, QCryptographicHash::Sha256).toHex());
        upload.offset += upload.block.size();
        QVERIFY(upload.prepare());
        QVERIFY(upload.final());
        QNetworkRequest b;
        upload.headers(b);
        QCOMPARE(b.rawHeader("X-Transfer"), a.rawHeader("X-Transfer"));
        QCOMPARE(b.rawHeader("X-Offset"), QByteArray::number(blockSize));
        QCOMPARE(b.rawHeader("X-Digest"),
                 QCryptographicHash::hash("abc", QCryptographicHash::Sha256).toHex());
        for (int status : {0, 408, 422, 429, 503})
            QVERIFY(retryable(status));
        for (int status : {201, 202, 303, 401, 409, 413, 507})
            QVERIFY(!retryable(status));
    }
    void browseAndExpire() {
        auto* network = new OfflineNetwork;
        SharedPage page(QUrl("https://example.invalid:8443/"), nullptr, network);
        QCOMPARE(page.objectName(), QString("sharedFiles"));
        auto* code = page.findChild<QLineEdit*>("sharedCode");
        auto* login = page.findChild<QPushButton*>("sharedSignIn");
        auto* files = page.findChild<QTreeWidget*>();
        QVERIFY(code && login && files);
        QCOMPARE(code->echoMode(), QLineEdit::Password);
        code->setText("a12345");
        QVERIFY(!login->isEnabled());
        code->setText("000000");
        QVERIFY(login->isEnabled());
        QCOMPARE(network->requests, 0);
        login->click();
        QVERIFY(code->text().isEmpty());
        QCOMPARE(network->data, QByteArray("code=000000"));
        const auto request = network->last->request();
        QCOMPARE(request.url().path(), QString("/login"));
        QCOMPARE(request.rawHeader("Origin"), QByteArray("https://example.invalid:8443"));
        QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        network->last->respond(303);
        QCOMPARE(network->last->url().path(), QString("/list"));
        network->last->respond(200,
                               "[{\"name\":\"<b>plain</"
                               "b>\",\"dir\":false,\"size\":3},{\"name\":\"..\",\"dir\":true},{\"name\":"
                               "\"a+b &%#\",\"dir\":true},{\"name\":\"<b>\",\"dir\":false,\"size\":1}]");
        QCOMPARE(files->topLevelItemCount(), 2);
        QCOMPARE(files->topLevelItem(1)->text(0), QString("<b>"));
        emit files->itemActivated(files->topLevelItem(0), 0);
        QCOMPARE(network->last->url().query(QUrl::FullyEncoded), QString("dir=a%2Bb%20%26%25%23"));
        network->last->respond(401);
        QCOMPARE(files->topLevelItemCount(), 0);
        QVERIFY(network->cookieJar()->cookiesForUrl(request.url()).isEmpty());
        QVERIFY(code->isEnabled());
    }
};
QTEST_MAIN(SharedTest)
#include "shared_test.moc"
