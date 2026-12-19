#include "window.h"
#include <QtWidgets>
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("JoeyRack Desktop");
    app.setOrganizationName("JoeyRack");
    app.setStyle("Fusion");
    QFont ui;
    ui.setFamilies({"Adwaita Sans", "Segoe UI", "Helvetica Neue", "Noto Sans"});
    ui.setPixelSize(15);
    app.setFont(ui);
    const auto home = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    Window w(home + "/inventory.json");
    w.show();
    if (app.arguments().contains("--capture")) {
        const QString out = qEnvironmentVariable("JR_QA");
        if (out.isEmpty())
            return 2;
        QTimer::singleShot(120, &w, [&app, &w, out]() {
            w.grab().save(out + "/overview.png");
            if (qEnvironmentVariableIsSet("JR_EXTENDED_QA")) {
                w.resize(1440, 940);
                app.processEvents();
                app.processEvents();
                w.grab().save(out + "/wide.png");
                w.resize(870, 670);
                app.processEvents();
                app.processEvents();
                w.grab().save(out + "/small.png");
                w.resize(1056, 893);
                for (auto name : {"actioncapacity", "actionports", "tileGuests", "tileStorage",
                                  "tileChanges", "tileCablemap", "tileFiles"}) {
                    w.openDevice();
                    app.processEvents();
                    auto btn = w.findChild<QPushButton*>(name);
                    if (!btn) {
                        app.exit(3);
                        return;
                    }
                    btn->click();
                    app.processEvents();
                    app.processEvents();
                    w.grab().save(out + "/" + name + ".png");
                }
            }
            int i = 0;
            for (auto& d : w.inventory.devices) {
                w.openDevice(d["id"].toString());
                app.processEvents();
                w.grab().save(out + "/device" + QString::number(i++) + ".png");
            }
            app.quit();
        });
    }
    return app.exec();
}