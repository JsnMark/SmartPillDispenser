#ifndef MAINPAGE_H
#define MAINPAGE_H

#include <QList>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

#include "page.hpp"

class QChart;
class QDateTimeAxis;
class QLabel;
class QLineSeries;
class QValueAxis;
class ServerClient;
struct UltrasonicReading;

class MainPage : public Page{
    Q_OBJECT
public:
    explicit MainPage(ServerClient* client, QWidget* parent = nullptr);
    QString title() const override;

private:
    void onUltrasonicReadings(const QVector<UltrasonicReading>& readings);
    void updateAxes();

    QLabel* statusLabel;
    QLineSeries* distanceSeries;
    QLineSeries* thresholdSeries;
    QDateTimeAxis* timeAxis;
    QValueAxis* distanceAxis;
    QList<QPointF> points; // x = ms since epoch, y = cm; oldest first
};

#endif // MAINPAGE_H
