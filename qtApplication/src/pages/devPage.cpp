#include <QString>
#include <QLabel>
#include <QHeaderView>
#include <QTableWidget>
#include <QVBoxLayout>
#include "devPage.hpp"
#include "serverClient.hpp"

// Oldest rows are dropped past this, so the table can't grow without bound.
// 500 readings at one per 200ms is about the last 100 seconds.
static const int MAX_READING_ROWS = 500;

enum ReadingColumn{ TimeColumn, UptimeColumn, DistanceColumn, ColumnCount };

DevPage::DevPage(ServerClient* client, QWidget* parent) : Page(parent){
    QLabel* label = new QLabel(title(), this);
    QFont font = label->font();
    font.setPointSize(14);
    label->setFont(font);

    serverStatusLabel = new QLabel(this);
    esp32StatusLabel = new QLabel(this);
    ultrasonicSummaryLabel = new QLabel("Ultrasonic: no data yet", this);

    readingsTable = new QTableWidget(0, ColumnCount, this);
    readingsTable->setHorizontalHeaderLabels({"Time", "ESP32 uptime", "Distance"});
    readingsTable->verticalHeader()->setVisible(false);
    readingsTable->verticalHeader()->setDefaultSectionSize(readingsTable->fontMetrics().height() + 6);
    readingsTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    readingsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    readingsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    readingsTable->setAlternatingRowColors(true);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(label);
    layout->addWidget(serverStatusLabel);
    layout->addWidget(esp32StatusLabel);
    layout->addWidget(ultrasonicSummaryLabel);
    layout->addWidget(readingsTable, 1); // the table takes the remaining space and scrolls

    serverStatusLabel->setText("Server (" + client->baseUrl().toString() + "): connecting...");
    onEsp32StateChanged(false);

    connect(client, &ServerClient::connectionStateChanged, this, &DevPage::onServerConnectionChanged);
    connect(client, &ServerClient::esp32StateChanged, this, &DevPage::onEsp32StateChanged);
    connect(client, &ServerClient::ultrasonicReadingsReceived, this, &DevPage::onUltrasonicReadings);
}

QString DevPage::title() const{
    return "Dev Page";
}

void DevPage::onServerConnectionChanged(bool connected){
    ServerClient* client = qobject_cast<ServerClient*>(sender());
    QString url = client ? client->baseUrl().toString() : QString();
    serverStatusLabel->setText(QString("Server (%1): %2").arg(url, connected ? "connected" : "unreachable"));
}

void DevPage::onEsp32StateChanged(bool connected){
    esp32StatusLabel->setText(QString("ESP32: %1").arg(connected ? "connected" : "not connected"));
}

static QTableWidgetItem* makeItem(const QString& text, Qt::Alignment align){
    QTableWidgetItem* item = new QTableWidgetItem(text);
    item->setTextAlignment(align | Qt::AlignVCenter);
    return item;
}

// Newest readings go at the top
void DevPage::onUltrasonicReadings(const QVector<UltrasonicReading>& readings){
    readingsTable->setUpdatesEnabled(false); // one repaint for the whole batch

    // readings arrive oldest first, so inserting each at row 0 leaves the newest on top
    for(const UltrasonicReading& r : readings){
        readingsTable->insertRow(0);
        readingsTable->setItem(0, TimeColumn,
            makeItem(r.time.toLocalTime().toString("HH:mm:ss.zzz"), Qt::AlignLeft));
        readingsTable->setItem(0, UptimeColumn,
            makeItem(QString("%1 s").arg(r.espMs / 1000.0, 0, 'f', 3), Qt::AlignRight));

        QTableWidgetItem* distance;
        if(r.distanceCm <= 0){
            distance = makeItem("no echo", Qt::AlignRight);
            distance->setForeground(readingsTable->palette().color(QPalette::PlaceholderText));
        } else {
            distance = makeItem(QString("%1 cm").arg(r.distanceCm, 0, 'f', 1), Qt::AlignRight);
        }
        readingsTable->setItem(0, DistanceColumn, distance);
    }

    // drop the oldest rows past the cap
    if(readingsTable->rowCount() > MAX_READING_ROWS){
        readingsTable->setRowCount(MAX_READING_ROWS);
    }
    readingsTable->setUpdatesEnabled(true);

    const UltrasonicReading& latest = readings.last();
    QString latestText = latest.distanceCm <= 0 ? QString("no echo")
                                                : QString("%1 cm").arg(latest.distanceCm, 0, 'f', 1);
    ultrasonicSummaryLabel->setText(QString("Ultrasonic: latest %1 at %2  (showing last %3 readings, max %4)")
        .arg(latestText, latest.time.toLocalTime().toString("HH:mm:ss"))
        .arg(readingsTable->rowCount()).arg(MAX_READING_ROWS));
}
