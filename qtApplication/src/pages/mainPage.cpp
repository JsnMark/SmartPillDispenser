#include <QChart>
#include <QChartView>
#include <QDateTime>
#include <QDateTimeAxis>
#include <QLabel>
#include <QLineSeries>
#include <QPen>
#include <QString>
#include <QValueAxis>
#include <QVBoxLayout>
#include <algorithm>

#include "mainPage.hpp"
#include "serverClient.hpp"

// how much history the graph shows, ending at the newest reading
static const qint64 WINDOW_MS = 2 * 60 * 1000;
// hard cap on stored points so memory stays bounded (2 min at one reading per 200ms is 600)
static const int MAX_POINTS = 1000;
// mirrors TRIGGER_DISTANCE_CM in firmware/include/config.h; drawn as a dashed line for reference
static const double TRIGGER_DISTANCE_CM = 5.0;
// y axis never shrinks below this, so a still scene doesn't zoom in on sensor noise
static const double MIN_Y_MAX_CM = 20.0;

MainPage::MainPage(ServerClient* client, QWidget* parent) : Page(parent){
    QLabel* label = new QLabel(title(), this);
    QFont font = label->font();
    font.setPointSize(14);
    label->setFont(font);

    statusLabel = new QLabel("Waiting for distance readings...", this);

    distanceSeries = new QLineSeries();
    distanceSeries->setName("Distance");

    thresholdSeries = new QLineSeries();
    thresholdSeries->setName(QString("Dispense threshold (%1 cm)").arg(TRIGGER_DISTANCE_CM));
    QPen thresholdPen(Qt::red);
    thresholdPen.setStyle(Qt::DashLine);
    thresholdPen.setWidth(1);
    thresholdSeries->setPen(thresholdPen);

    QChart* chart = new QChart();
    chart->addSeries(distanceSeries);
    chart->addSeries(thresholdSeries);
    chart->legend()->setAlignment(Qt::AlignBottom);
    chart->setMargins(QMargins(4, 4, 4, 4));

    timeAxis = new QDateTimeAxis();
    timeAxis->setFormat("HH:mm:ss");
    timeAxis->setTitleText("Time");
    timeAxis->setTickCount(7);
    chart->addAxis(timeAxis, Qt::AlignBottom);

    distanceAxis = new QValueAxis();
    distanceAxis->setTitleText("Distance (cm)");
    distanceAxis->setLabelFormat("%.0f");
    chart->addAxis(distanceAxis, Qt::AlignLeft);

    for(QLineSeries* series : {distanceSeries, thresholdSeries}){
        series->attachAxis(timeAxis);
        series->attachAxis(distanceAxis);
    }

    QDateTime now = QDateTime::currentDateTime();
    timeAxis->setRange(now.addMSecs(-WINDOW_MS), now);
    distanceAxis->setRange(0, MIN_Y_MAX_CM);

    QChartView* chartView = new QChartView(chart, this); // view takes ownership of the chart
    chartView->setRenderHint(QPainter::Antialiasing);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(label);
    layout->addWidget(statusLabel);
    layout->addWidget(chartView, 1);

    // updates automatically whenever the client brings in new readings (about every 4s)
    connect(client, &ServerClient::ultrasonicReadingsReceived, this, &MainPage::onUltrasonicReadings);
}

QString MainPage::title() const{
    return "Main Page";
}

void MainPage::onUltrasonicReadings(const QVector<UltrasonicReading>& readings){
    for(const UltrasonicReading& r : readings){
        if(r.distanceCm <= 0) continue; // no echo: leave it out rather than plotting a drop to 0
        points.append(QPointF(r.time.toMSecsSinceEpoch(), r.distanceCm));
    }
    if(points.isEmpty()) return;

    // keep only what's inside the window, and never more than MAX_POINTS
    qint64 cutoff = static_cast<qint64>(points.last().x()) - WINDOW_MS;
    qsizetype firstKept = 0;
    while(firstKept < points.size() && points[firstKept].x() < cutoff) ++firstKept;
    firstKept = std::max(firstKept, points.size() - MAX_POINTS);
    points.remove(0, firstKept);

    distanceSeries->replace(points); // one redraw for the whole batch
    updateAxes();

    const QPointF& latest = points.last();
    statusLabel->setText(QString("Latest: %1 cm at %2")
        .arg(latest.y(), 0, 'f', 1)
        .arg(QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(latest.x())).toString("HH:mm:ss")));
}

void MainPage::updateAxes(){
    qint64 endMs = static_cast<qint64>(points.last().x());
    QDateTime end = QDateTime::fromMSecsSinceEpoch(endMs);
    QDateTime start = end.addMSecs(-WINDOW_MS);
    timeAxis->setRange(start, end);

    double maxCm = MIN_Y_MAX_CM;
    for(const QPointF& p : points) maxCm = std::max(maxCm, p.y());
    distanceAxis->setRange(0, maxCm * 1.1);
    distanceAxis->applyNiceNumbers();

    thresholdSeries->replace({QPointF(start.toMSecsSinceEpoch(), TRIGGER_DISTANCE_CM),
                              QPointF(endMs, TRIGGER_DISTANCE_CM)});
}
