#ifndef DEVPAGE_H
#define DEVPAGE_H

#include <QWidget>
#include <QString>
#include <QVector>

#include "page.hpp"

class QLabel;
class QTableWidget;
class ServerClient;
struct UltrasonicReading;

class DevPage : public Page{
    Q_OBJECT
public:
    explicit DevPage(ServerClient* client, QWidget* parent = nullptr);
    QString title() const override;

private:
    void onServerConnectionChanged(bool connected);
    void onEsp32StateChanged(bool connected);
    void onUltrasonicReadings(const QVector<UltrasonicReading>& readings);

    QLabel* serverStatusLabel;
    QLabel* esp32StatusLabel;
    QLabel* ultrasonicSummaryLabel;
    QTableWidget* readingsTable;
};

#endif // DEVPAGE_H
