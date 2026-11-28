#ifndef NETWORK_H
#define NETWORK_H

// Starts connecting to the WiFi network in secrets.h. Does not wait for the connection.
void initWifi();

// Buffers a distance reading; once a payload fills up it is queued for sending.
void recordDistance(float distanceCm, unsigned long now);

// Queues the readings collected so far for sending now, instead of waiting for the payload to fill.
// The payload keeps its full size on the wire; its count field says how many readings are valid.
void flushPayload();

// Call every loop iteration. Retries WiFi every WIFI_RETRY_MS and the MQTT broker every MQTT_RETRY_MS
// while they're down, then publishes a queued payload if there is one.
// A broker connect attempt blocks (DNS + TLS handshake), for up to a few seconds if it fails.
void handleWifi(unsigned long now);

#endif // NETWORK_H
