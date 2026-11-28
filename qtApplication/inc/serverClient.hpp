#ifndef SERVERCLIENT_H
#define SERVERCLIENT_H

#include <QDateTime>
#include <QObject>
#include <QUrl>
#include <QVector>

// One ultrasonic reading as reported by the server.
struct UltrasonicReading{
    QDateTime time;   // wall-clock time, estimated from when the server received the payload
    quint32   espMs;  // ESP32 millis() when the reading was taken
    float     distanceCm; // 0 = no echo
};

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// Polls the Python server's HTTP API and emits signals when new data arrives.
// Owned by MainWindow; pages connect to its signals instead of doing networking themselves.
class ServerClient : public QObject{
    Q_OBJECT
public:
    // The base URL can be overridden with the SERVER_URL environment variable
    explicit ServerClient(QObject* parent = nullptr);

    QUrl baseUrl() const;
    bool isConnected() const;

    void start(int intervalMs = 1000);
    void stop();

signals:
    // every reading from payloads newer than the last poll, oldest first
    void ultrasonicReadingsReceived(const QVector<UltrasonicReading>& readings);
    void connectionStateChanged(bool connected);
    void esp32StateChanged(bool connected);

private:
    void poll();
    void fetchStatus();
    void fetchNewUltrasonic();
    bool handleReplyError(QNetworkReply* reply);
    void setConnected(bool connected);

    QNetworkAccessManager* network;
    QTimer* timer;
    QUrl base;
    bool connected = false;
    bool esp32Connected = false;
    qint64 lastSeq = 0; // seq of the newest payload we've emitted; we ask the server for anything after it
};

#endif // SERVERCLIENT_H
