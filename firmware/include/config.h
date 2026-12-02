#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

// ---- Ultrasonic sensor ----
constexpr int TRIG_PIN = 12;
constexpr int ECHO_PIN = 14;
constexpr unsigned long PING_INTERVAL_MS = 200;

// ---- Stepper (28BYJ-48) ----
constexpr int IN1_PIN = 27;
constexpr int IN2_PIN = 26;
constexpr int IN3_PIN = 25;
constexpr int IN4_PIN = 33;
// full-step mode: 2048 steps per revolution -> 512 steps per 90 degrees
constexpr long STEPS_PER_REV = 2048;
constexpr long DISPENSE_STEPS = STEPS_PER_REV / 4;
// +1 clockwise -1 counter clockwise
constexpr int STEPPER_CW_DIR = 1;

// ---- Dispense trigger ----
// trigger when an object is closer than this
constexpr float TRIGGER_DISTANCE_CM = 5.0;
// number of close readings in a row needed to dispense (filters out single noisy pings)
constexpr unsigned int TRIGGER_CONSECUTIVE_READINGS = 3;
// rearm only after the object moves past this (hysteresis so noise around 5cm doesn't double-trigger)
constexpr float REARM_DISTANCE_CM = 7.0;

// ---- Network ----
// WiFi + broker credentials are typed over serial and stored in NVS (credentials.cpp).
constexpr unsigned long PROVISION_WINDOW_MS = 3000; // at boot, time to type PROVISION / FORGET on serial
constexpr uint16_t MQTT_PORT = 8883;           // MQTT over TLS
constexpr unsigned long WIFI_RETRY_MS = 10000; // how often to retry joining WiFi while it's down
constexpr unsigned long MQTT_RETRY_MS = 10000; // how often to retry the broker while it's down (each try blocks)
constexpr uint16_t MQTT_KEEPALIVE_S = 30;      // must be longer than a rotation, since we don't service MQTT then
constexpr uint16_t MQTT_SOCKET_TIMEOUT_S = 5;  // max time one connect/publish may block
// topics: <base>/ultrasonic (binary UltrasonicPayload), <base>/status ("online"/"offline", retained)
#define MQTT_TOPIC_BASE "pilldispenser/dispenser-1"

#endif // CONFIG_H
