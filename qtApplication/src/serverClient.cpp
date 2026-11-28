#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrlQuery>

#include "serverClient.hpp"

// 127.0.0.1, not localhost: localhost resolves to IPv6 ::1 first, and the Flask server only listens on IPv4
static const char* DEFAULT_SERVER_URL = "http://127.0.0.1:8000";
static const int REQUEST_TIMEOUT_MS = 2000;

ServerClient::ServerClient(QObject* parent) : QObject(parent){
    network = new QNetworkAccessManager(this);
    timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &ServerClient::poll);

    QString url = qEnvironmentVariable("SERVER_URL", DEFAULT_SERVER_URL);
    base = QUrl(url);
}

QUrl ServerClient::baseUrl() const{
    return base;
}

bool ServerClient::isConnected() const{
    return connected;
}

void ServerClient::start(int intervalMs){
    timer->start(intervalMs);
    poll(); // don't wait a full interval for the first update
}

void ServerClient::stop(){
    timer->stop();
}

void ServerClient::poll(){
    fetchStatus();
    fetchNewUltrasonic();
}

// Returns true if the reply failed (and updates connection state accordingly)
bool ServerClient::handleReplyError(QNetworkReply* reply){
    QNetworkReply::NetworkError err = reply->error();
    if(err == QNetworkReply::NoError){
        setConnected(true);
        return false;
    }
    // an HTTP error status (e.g. 404 "no data yet") still means the server is reachable
    bool serverReachable = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
    setConnected(serverReachable);
    return true;
}

void ServerClient::fetchStatus(){
    QNetworkRequest req(base.resolved(QUrl("/status")));
    req.setTransferTimeout(REQUEST_TIMEOUT_MS);
    QNetworkReply* reply = network->get(req);

    connect(reply, &QNetworkReply::finished, this, [this, reply](){
        reply->deleteLater();
        if(handleReplyError(reply)){
            if(esp32Connected){
                esp32Connected = false;
                emit esp32StateChanged(false);
            }
            return;
        }
        QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        // a restarted server numbers payloads from 1 again; without this we'd wait for it to pass lastSeq
        QJsonValue latest = obj.value("latest_seq");
        if(!latest.isNull() && latest.toInteger() < lastSeq){
            lastSeq = 0;
        }
        bool esp32 = obj.value("esp32_connected").toBool();
        if(esp32 != esp32Connected){
            esp32Connected = esp32;
            emit esp32StateChanged(esp32);
        }
    });
}

void ServerClient::fetchNewUltrasonic(){
    QUrl url = base.resolved(QUrl("/ultrasonic"));
    QUrlQuery query;
    query.addQueryItem("since", QString::number(lastSeq));
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setTransferTimeout(REQUEST_TIMEOUT_MS);
    QNetworkReply* reply = network->get(req);

    connect(reply, &QNetworkReply::finished, this, [this, reply](){
        reply->deleteLater();
        if(handleReplyError(reply)) return;

        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
        if(parseError.error != QJsonParseError::NoError || !doc.isArray()){
            qWarning() << "ServerClient: bad JSON from /ultrasonic:" << parseError.errorString();
            return;
        }

        QVector<UltrasonicReading> readings;
        for(const QJsonValue& payloadValue : doc.array()){ // payloads come oldest first
            QJsonObject payload = payloadValue.toObject();
            qint64 seq = payload.value("seq").toInteger();
            if(seq <= lastSeq) continue; // two polls can overlap; don't emit a payload twice
            lastSeq = seq;

            QJsonArray timestamps = payload.value("timestamps").toArray();
            QJsonArray distances = payload.value("distances").toArray();
            if(timestamps.isEmpty() || timestamps.size() != distances.size()) continue;

            // The ESP32 only knows time since boot, so anchor the payload's last reading to when the
            // server received it and place the others relative to that. Unsigned subtraction handles
            // millis() wrapping around after ~49 days.
            qint64 receivedMs = qRound64(payload.value("received_at").toDouble() * 1000.0);
            quint32 lastEspMs = static_cast<quint32>(timestamps.last().toInteger());
            for(qsizetype i = 0; i < timestamps.size(); ++i){
                quint32 espMs = static_cast<quint32>(timestamps[i].toInteger());
                quint32 ageMs = lastEspMs - espMs;
                readings.append({
                    QDateTime::fromMSecsSinceEpoch(receivedMs - ageMs),
                    espMs,
                    static_cast<float>(distances[i].toDouble()),
                });
            }
        }
        if(!readings.isEmpty()){
            emit ultrasonicReadingsReceived(readings);
        }
    });
}

void ServerClient::setConnected(bool c){
    if(c == connected) return;
    connected = c;
    emit connectionStateChanged(c);
}
