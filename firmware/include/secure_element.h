#ifndef SECURE_ELEMENT_H
#define SECURE_ELEMENT_H

#include <stddef.h>
#include <stdint.h>

// ATECC608A secure element (Qwiic, I2C 0x60). Holds the device's P-256 private key in slot 0;
// the key never leaves the chip, we only ask the chip to sign with it.
//
// This code only READS the chip's configuration. It never writes the config zone and never locks
// anything: locking is permanent. A chip that is not provisioned is reported, not "fixed".

// Call once in setup(). Starts I2C, reads the config zone, checks the lock bits and reads the
// slot 0 public key. If anything is missing, signing stays off and the rest of the device still works.
void initSecureElement();

// True once the chip was found, is provisioned (config + data/OTP locked) and its public key was read.
bool secureElementReady();

// The slot 0 public key, X||Y (64 bytes), as 128 lowercase hex chars. Empty string if not ready.
const char* devicePublicKeyHex();

// Signs the exact bytes of data with the slot 0 key: SHA-256 on the ESP32, ECDSA (ES256) on the chip.
// digestHex gets the SHA-256 as 64 hex chars (65 with '\0'), sigHex gets r||s as 128 hex chars (129 with '\0').
// Blocks for roughly 50-100 ms. Returns false on any error.
bool signPayload(const uint8_t* data, size_t len, char* digestHex, char* sigHex);

// Prints serial number, lock flags, public key and sign counters to serial.
void printSecureElementStatus();

// Bytes -> lowercase hex. out needs 2*len+1 chars.
void toHex(const uint8_t* data, size_t len, char* out);

#endif // SECURE_ELEMENT_H
