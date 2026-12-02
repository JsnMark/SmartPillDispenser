#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include "config.h"
#include "ca_cert.h"
#include "credentials.h"
#include "ultrasonic.h"
#include "network.h"
#include "secure_element.h"

static WiFiClientSecure secureClient; // TLS socket underneath MQTT
static PubSubClient mqtt(secureClient);

static const char* TOPIC_ULTRASONIC = MQTT_TOPIC_BASE "/ultrasonic";
static const char* TOPIC_STATUS     = MQTT_TOPIC_BASE "/status";
static const char* TOPIC_SIG        = MQTT_TOPIC_BASE "/ultrasonic/sig";
static const char* TOPIC_PUBKEY     = MQTT_TOPIC_BASE "/pubkey";
static char mqttClientId[32]; // must be unique per device on the broker: built from the MAC

#define NUM_PAYLOADS 2
static UltrasonicPayload payloads[NUM_PAYLOADS];
static UltrasonicPayload* current_payload = payloads; 
static unsigned int current_payload_idx = 0; // ultrasonic puts in idx, wifi reads from !idx
static bool payload_ready_flag = false;

static unsigned long lastMqttAttempt = 0;    // last broker connect attempt
static unsigned long lastWifiAttempt = 0;    // last WiFi.begin() call
static bool wifiConnected = false;

static const char* wifiStatusName(wl_status_t status){
    switch(status){
        case WL_NO_SSID_AVAIL:   return "network not found";
        case WL_CONNECT_FAILED:  return "connection failed (wrong password?)";
        case WL_CONNECTION_LOST: return "connection lost";
        case WL_DISCONNECTED:    return "disconnected";
        case WL_IDLE_STATUS:     return "idle";
        default:                 return "unknown";
    }
}

static void beginWifi(unsigned long now){
    lastWifiAttempt = now;
    Serial.printf("Connecting to WiFi \"%s\"...\n", creds.wifiSsid.c_str());
    WiFi.disconnect(); // abandon any attempt still in progress
    WiFi.begin(creds.wifiSsid.c_str(), creds.wifiPass.c_str()); // returns immediately; connection happens in the background
}

static const char* mqttStateName(int state){
    switch(state){
        case MQTT_CONNECTION_TIMEOUT:      return "timed out";
        case MQTT_CONNECTION_LOST:         return "connection lost";
        case MQTT_CONNECT_FAILED:          return "couldn't open TLS connection (check host/port/certificate)";
        case MQTT_DISCONNECTED:            return "disconnected";
        case MQTT_CONNECT_BAD_PROTOCOL:    return "bad protocol";
        case MQTT_CONNECT_BAD_CLIENT_ID:   return "client id rejected";
        case MQTT_CONNECT_UNAVAILABLE:     return "broker unavailable";
        case MQTT_CONNECT_BAD_CREDENTIALS: return "bad username/password";
        case MQTT_CONNECT_UNAUTHORIZED:    return "not authorized";
        default:                           return "unknown";
    }
}

void initWifi(){
    // don't let the WiFi driver keep its own copy of the password in flash: ours lives in NVS,
    // so FORGET can erase it. Must be called before the driver starts.
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    Serial.print("ESP32 MAC Address: ");
    Serial.println(WiFi.macAddress());

    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(mqttClientId, sizeof(mqttClientId), "pilldispenser-%02x%02x%02x", mac[3], mac[4], mac[5]);

    if(strlen(MQTT_CA_CERT) > 10){
        secureClient.setCACert(MQTT_CA_CERT);
    } else {
        Serial.println("WARNING: no MQTT CA certificate in ca_cert.h, broker identity will NOT be verified");
        secureClient.setInsecure();
    }
    // without these a broker that can't be reached blocks connect() silently for up to 30 s + 120 s
    secureClient.setTimeout(TLS_CONNECT_TIMEOUT_S);
    secureClient.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
    // PubSubClient keeps this pointer, so creds.mqttHost must not change after this
    mqtt.setServer(creds.mqttHost.c_str(), MQTT_PORT);
    mqtt.setBufferSize(512); // default 256 is too tight for a 164-byte payload + topic + header
    mqtt.setKeepAlive(MQTT_KEEPALIVE_S);
    mqtt.setSocketTimeout(MQTT_SOCKET_TIMEOUT_S);

    beginWifi(millis());
}

// Returns true once WiFi is up. While it's down, retries WiFi.begin() every WIFI_RETRY_MS.
static bool ensureWifi(unsigned long now){
    bool up = WiFi.status() == WL_CONNECTED;
    if(up != wifiConnected){
        wifiConnected = up;
        if(up){
            Serial.print("WiFi connected, ESP32 IP Address: ");
            Serial.println(WiFi.localIP()); // Prints the IP assigned by your phone
        } else {
            Serial.println("WiFi lost, will retry");
            secureClient.stop();
        }
    }
    if(!up && now - lastWifiAttempt >= WIFI_RETRY_MS){
        wl_status_t status = WiFi.status();
        Serial.printf("WiFi connect failed: %s (status %d), retrying\n", wifiStatusName(status), (int)status);
        beginWifi(now);
    }
    return up;
}

// Queues the payload being filled for sending (even if it isn't full) and starts filling the other one.
static void queueCurrentPayload(){
    Serial.printf("Queueing payload: %u readings, t=%lu..%lu ms\n", current_payload->count,
                  (unsigned long)current_payload->readings[0].t_ms,
                  (unsigned long)current_payload->readings[current_payload->count - 1].t_ms);
    current_payload_idx = (current_payload_idx + 1) % NUM_PAYLOADS;
    current_payload = &payloads[current_payload_idx];
    current_payload->count = 0;
    payload_ready_flag = true;
}

void recordDistance(float distanceCm, unsigned long now){
    if(current_payload->count == 0){
        current_payload->payload_id = ULTRASONIC_PAYLOAD_ID;
        current_payload->reserved = 0;
    }

    UltrasonicReading& reading = current_payload->readings[current_payload->count];
    reading.t_ms = (uint32_t)now;
    reading.distance_cm = distanceCm;
    ++current_payload->count;

    if(current_payload->count >= ULTRASONIC_READINGS_PER_PAYLOAD){
        queueCurrentPayload();
    }
}

void flushPayload(){
    if(current_payload->count == 0) return; // nothing to send
    queueCurrentPayload();
}

// Returns true while connected to the broker. While it's down, retries every MQTT_RETRY_MS.
// A connect attempt (DNS + TLS handshake) blocks, for up to a few seconds if the broker is unreachable.
static bool ensureMqtt(unsigned long now){
    if(mqtt.connected()) return true;
    if(lastMqttAttempt != 0 && now - lastMqttAttempt < MQTT_RETRY_MS) return false;
    lastMqttAttempt = now;

    Serial.printf("Connecting to MQTT broker %s:%u as %s...\n", creds.mqttHost.c_str(), MQTT_PORT, mqttClientId);
    // last will: if we drop off without saying goodbye, the broker publishes "offline" for us
    bool ok = mqtt.connect(mqttClientId, creds.mqttUser.c_str(), creds.mqttPass.c_str(),
                           TOPIC_STATUS, 1, true, "offline");
    if(!ok){
        int state = mqtt.state();
        Serial.printf("MQTT connect failed: %s (state %d), retrying in %lus\n",
                      mqttStateName(state), state, MQTT_RETRY_MS / 1000);
        char tlsError[100];
        if(secureClient.lastError(tlsError, sizeof(tlsError)) != 0){
            Serial.printf("  TLS error: %s\n", tlsError);
        }
        return false;
    }
    Serial.println("Connected to MQTT broker");
    mqtt.publish(TOPIC_STATUS, "online", true); // retained, so the server sees it even if it subscribes later
    if(secureElementReady()){
        mqtt.publish(TOPIC_PUBKEY, devicePublicKeyHex(), true); // retained, so a verifier can always find it
    }
    return true;
}

void handleWifi(unsigned long now){
    if(!ensureWifi(now)) return;
    if(!ensureMqtt(now)) return;
    mqtt.loop(); // keepalive pings; must run regularly while connected

    if(!payload_ready_flag) return;
    // the buffer that was just filled is the one NOT at current_payload_idx
    UltrasonicPayload* ready = &payloads[(current_payload_idx + 1) % NUM_PAYLOADS];
    if(!mqtt.publish(TOPIC_ULTRASONIC, (const uint8_t*)ready, sizeof(UltrasonicPayload), false)){
        Serial.println("MQTT publish failed, will retry");
        return; // flag stays set, retry this payload (after reconnecting if the connection dropped)
    }
    Serial.printf("Published %u bytes to %s\n", sizeof(UltrasonicPayload), TOPIC_ULTRASONIC);
    payload_ready_flag = false;

    // sign the exact bytes just published, so the server can check they came from this chip unaltered
    if(secureElementReady()){
        char digestHex[65], sigHex[129];
        if(signPayload((const uint8_t*)ready, sizeof(UltrasonicPayload), digestHex, sigHex)){
            char sigMsg[256];
            snprintf(sigMsg, sizeof(sigMsg), "{\"alg\":\"ES256\",\"sha256\":\"%s\",\"sig\":\"%s\"}", digestHex, sigHex);
            if(mqtt.publish(TOPIC_SIG, sigMsg, false)){
                Serial.printf("SIG %s\n", sigHex);
            } else {
                Serial.println("MQTT publish of signature failed");
            }
        } else {
            Serial.println("SIG FAILED (ATECC608A did not sign)");
        }
    }
}

void networkGoOffline(){
    if(!mqtt.connected()) return;
    // a clean disconnect tells the broker we left on purpose, so it does NOT send the last will: say it ourselves
    mqtt.publish(TOPIC_STATUS, "offline", true);
    mqtt.disconnect();
}

void printNetworkStatus(){
    wl_status_t status = WiFi.status();
    if(status == WL_CONNECTED){
        Serial.printf("  WiFi          : connected, IP %s, RSSI %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    } else {
        Serial.printf("  WiFi          : %s\n", wifiStatusName(status));
    }
    Serial.printf("  MQTT          : %s (client id %s)\n",
                  mqtt.connected() ? "connected" : mqttStateName(mqtt.state()), mqttClientId);
}
