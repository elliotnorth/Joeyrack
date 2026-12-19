#pragma once
#include "inventory.h"
#include <QWidget>
class QVBoxLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class Window : public QWidget {
  public:
    Inventory inventory;
    explicit Window(QString path);
    void openDevice(QString id = {});

  private:
    QString selected;
    bool loaded = false;
    class QStackedWidget *stack = nullptr, *bar = nullptr;
    class QLineEdit* query = nullptr;
    class QListWidget* results = nullptr;
    QLabel* caption = nullptr;
    QWidget *content = nullptr, *files = nullptr, *extra = nullptr, *detailHead = nullptr;
    QWidget* beforeSearch = nullptr;
    void searchMode(bool open);
    void findItems();
    void go(QString target);
    void showAccess();
    void connectivity();
    void showMachines(bool pools);
    void newPage(QString target, QString title);
    void details(QJsonObject obj, bool pool);
    QVBoxLayout *nav = nullptr, *body = nullptr;
    QLabel *heading = nullptr, *sub = nullptr;
    QHBoxLayout* actions = nullptr;
    QScrollArea* scroll = nullptr;
    int currentPort = 0;
    bool busy = false;
    void overview();
    void records(const QJsonArray& guests, const QJsonArray& pools);
    void constrainWidth();
    void resizeEvent(QResizeEvent*) override;
    QVBoxLayout* page = nullptr;
    void network(const QJsonObject&);
    void compute(const QJsonObject&);
    void editDevice(QString id = {});
    void refresh(QString id);
    void importSnapshot(QString id);
    void problem(QString text);
    void updateNavigation();
};