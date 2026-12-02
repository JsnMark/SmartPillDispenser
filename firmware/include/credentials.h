#ifndef CREDENTIALS_H
#define CREDENTIALS_H

#include <Arduino.h>

// Secrets are never compiled into the firmware. They are typed once over the serial monitor
// and stored in this board's NVS flash (Preferences library).
struct Credentials {
    String wifiSsid, wifiPass;
    String mqttHost;           // e.g. abc123.ala.us-east-1.emqxsl.com (no "mqtts://", no port)
    String mqttUser, mqttPass;
};

// Filled in by setupCredentials() and never changed while running:
// PubSubClient keeps a pointer to mqttHost, so changing credentials always reboots the board.
extern Credentials creds;

// Call once in setup(), before initWifi(). Gives the user windowMs to type PROVISION (enter new
// credentials) or FORGET (erase saved ones), then loads credentials from NVS. If none are saved,
// it asks for them over serial and blocks until they are entered.
void setupCredentials(unsigned long windowMs);

// Call every loop iteration. Handles commands typed on the serial monitor:
// HELP, STATUS, PROVISION (enter new credentials, then reboot), FORGET (erase credentials, then reboot).
void pollConsole();

#endif // CREDENTIALS_H
