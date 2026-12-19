#pragma once
#include <QString>
#include <functional>

class Inventory;
class QWidget;
QWidget* historyPage(Inventory& inventory, std::function<void(QString)> openDevice,
                     QWidget* parent = nullptr);
int healthCount(const Inventory& inventory);
