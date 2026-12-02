#include <Arduino.h>
#include "config.h"
#include "ultrasonic.h"
#include "dispenser.h"
#include "network.h"
#include "credentials.h"
#include "secure_element.h"

static bool triggerArmed = true;
static unsigned int closeReadingStreak = 0; // consecutive readings under TRIGGER_DISTANCE_CM
static unsigned long lastPing = 0;

void setup() {
    Serial.begin(115200); 
    delay(1000);
    setupCredentials(PROVISION_WINDOW_MS); // blocks until WiFi/MQTT credentials exist in flash
    initUltrasonic();
    initStepper();
    initSecureElement(); // before initWifi: the pubkey is published on the first broker connect
    initWifi();
}

// Fires once per approach, and only after TRIGGER_CONSECUTIVE_READINGS close readings in a row.
// An object must then leave (> REARM_DISTANCE_CM) before it can trigger again.
static void checkDispenseTrigger(float distance){
    if(distance <= 0){ // 0 = no echo / out of range: not a close reading, so it breaks the streak
        closeReadingStreak = 0;
        return;
    }

    if(distance < TRIGGER_DISTANCE_CM){
        ++closeReadingStreak;
    } else {
        closeReadingStreak = 0;
    }

    if(triggerArmed && closeReadingStreak >= TRIGGER_CONSECUTIVE_READINGS && !isDispensing()){
        triggerArmed = false;
        closeReadingStreak = 0;
        startDispense();
        // send the readings that led up to this dispense instead of waiting for the payload to fill.
        // networking pauses during the turn, so it goes out as soon as the turn finishes.
        flushPayload();
    } else if(!triggerArmed && distance > REARM_DISTANCE_CM){
        triggerArmed = true;
    }
}

static void handleUltraSonicSensor(unsigned long now){
    // pulseIn() blocks for up to 30ms, which would stall the stepper, so don't ping while moving
    if(isDispensing()) return;
    if(now - lastPing < PING_INTERVAL_MS) return;
    lastPing = now;

    float distanceCm = readDistanceCm();
    Serial.print("Distance (cm): ");
    Serial.println(distanceCm);

    // record first so the reading that triggers a dispense is included in the flushed payload
    recordDistance(distanceCm, now);
    checkDispenseTrigger(distanceCm);
}

void loop() {
    unsigned long now = millis();
    // PROVISION blocks, so don't take commands mid-turn (typed characters wait in the serial buffer)
    if(!isDispensing()) pollConsole();
    handleUltraSonicSensor(now);
    // server connect/send can block, which would stall the stepper, so leave networking until the turn is done
    if(!isDispensing()) handleWifi(now);
    handleStepperMotor();
}
