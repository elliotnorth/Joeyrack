#pragma once
#include <QString>
#include <functional>

class QWidget;
class Inventory;

QWidget* cablesPage(Inventory& inventory, std::function<void(QString)> openDevice,
                    QWidget* parent = nullptr);
