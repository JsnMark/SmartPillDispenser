#ifndef ULTRASONIC_H
#define ULTRASONIC_H

#include <stdint.h>

#define ULTRASONIC_PAYLOAD_ID 1
#define ULTRASONIC_READINGS_PER_PAYLOAD 20

// One distance reading and when it was taken.
// Each reading carries its own timestamp because readings pause while the motor turns,
// so the time of a reading can't be derived from the payload start time + an interval.
typedef struct __attribute__((packed)) {
    uint32_t t_ms;        // millis() when the reading was taken
    float    distance_cm; // 0 = no echo
} UltrasonicReading;

// Wire format, little-endian (Python: struct "<BBH" + "If" * count):
// [0 ][1    ][2-3    ][4 - 163                 ]
// [id][count][reserved][readings (8 bytes each)]
typedef struct __attribute__((packed)) {
    uint8_t           payload_id; // ULTRASONIC_PAYLOAD_ID
    uint8_t           count;      // number of valid entries in readings
    uint16_t          reserved;   // always 0, keeps readings 4-byte aligned
    UltrasonicReading readings[ULTRASONIC_READINGS_PER_PAYLOAD];
} UltrasonicPayload;

static_assert(sizeof(UltrasonicReading) == 8, "UltrasonicReading must be 8 bytes on the wire");
static_assert(sizeof(UltrasonicPayload) == 4 + 8 * ULTRASONIC_READINGS_PER_PAYLOAD,
              "UltrasonicPayload layout must match the server's struct format");

void initUltrasonic();

// Blocks for up to 30ms. Returns distance in cm, or 0 if no echo was received.
float readDistanceCm();

#endif // ULTRASONIC_H
