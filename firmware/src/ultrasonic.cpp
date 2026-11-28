#include <Arduino.h>
#include "config.h"
#include "ultrasonic.h"

// sound speed in cm/microsecond
#define SOUND_SPEED 0.034

void initUltrasonic(){
    pinMode(TRIG_PIN, OUTPUT); 
    pinMode(ECHO_PIN, INPUT); 
}

float readDistanceCm(){
    // clear the TRIG_PIN by setting it LOW for 2 microseconds
    digitalWrite(TRIG_PIN, LOW); delayMicroseconds(2);
    // Trigger the sensor by setting the TRIG_PIN HIGH for 10 microseconds
    digitalWrite(TRIG_PIN, HIGH); delayMicroseconds(10);
    digitalWrite(TRIG_PIN, LOW);
    // Read the ECHO_PIN, returns the sound wave travel time in microseconds
    long duration = pulseIn(ECHO_PIN, HIGH, 30000); // 30ms timeout
    return duration * SOUND_SPEED / 2; // 0 means no echo
}
