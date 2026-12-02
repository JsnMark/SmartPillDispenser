#include <Arduino.h>
#include <Wire.h>
#include <SparkFun_ATECCX08a_Arduino_Library.h>
#include <mbedtls/md.h>
#include "config.h"
#include "secure_element.h"

static ATECCX08A atecc;
static bool chipFound = false;
static bool eccSigning = false;          // true only if the chip is provisioned and we read the key
static uint8_t devicePubKey[64];         // X||Y of the slot 0 key
static char devicePubKeyHex[129] = "";
static char serialHex[2 * SERIAL_NUMBER_SIZE + 1] = "";
static uint32_t sigOk = 0, sigFail = 0;

void toHex(const uint8_t* data, size_t len, char* out){
    static const char* digits = "0123456789abcdef";
    for(size_t i = 0; i < len; i++){
        out[2 * i]     = digits[data[i] >> 4];
        out[2 * i + 1] = digits[data[i] & 0x0F];
    }
    out[2 * len] = '\0';
}

void initSecureElement(){
    if(!USE_ATECC608A){
        Serial.println("ATECC608A disabled (USE_ATECC608A = false in config.h). Payloads will not be signed.");
        return;
    }

    // default 100 kHz: the ATECC608A wake-up pulse relies on it
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);

    if(!atecc.begin(ATECC608A_ADDR, Wire, Serial)){
        Serial.println("ATECC608A not found at 0x60 (check the Qwiic cable). Continuing without signing.");
        return;
    }
    chipFound = true;

    // a READ of the config zone, changes nothing on the chip
    if(!atecc.readConfigZone(false)){
        Serial.println("ATECC608A: could not read the config zone. Continuing without signing.");
        return;
    }
    toHex(atecc.serialNumber, SERIAL_NUMBER_SIZE, serialHex);
    Serial.printf("ATECC608A serial %s\n", serialHex);
    Serial.printf("  config zone locked: %s\n", atecc.configLockStatus ? "yes" : "no");
    Serial.printf("  data/OTP locked   : %s\n", atecc.dataOTPLockStatus ? "yes" : "no");
    Serial.printf("  slot 0 locked     : %s\n", atecc.slot0LockStatus ? "yes" : "no");

    // NEVER call writeConfigSparkFun(), lockConfig(), lockDataAndOTP(), lockDataSlot0(), lock()
    // or createNewKeyPair() here: locking is permanent.
    if(!atecc.configLockStatus || !atecc.dataOTPLockStatus){
        Serial.println("ATECC608A NOT PROVISIONED (do not lock it from this firmware). Continuing without signing.");
        return;
    }

    // computes the public half of the slot 0 key; the private key never leaves the chip
    if(!atecc.generatePublicKey(0, false)){
        Serial.println("ATECC608A: could not read the slot 0 public key. Continuing without signing.");
        return;
    }
    memcpy(devicePubKey, atecc.publicKey64Bytes, sizeof(devicePubKey));
    toHex(devicePubKey, sizeof(devicePubKey), devicePubKeyHex);
    Serial.printf("ATECC608A public key (slot 0): %s\n", devicePubKeyHex);
    eccSigning = true;
}

bool secureElementReady(){
    return eccSigning;
}

const char* devicePublicKeyHex(){
    return devicePubKeyHex;
}

bool signPayload(const uint8_t* data, size_t len, char* digestHex, char* sigHex){
    if(!eccSigning) return false;

    uint8_t digest[32];
    int ret = mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), data, len, digest);
    if(ret != 0){
        Serial.printf("SHA-256 failed (mbedtls error %d)\n", ret);
        sigFail++;
        return false;
    }

    // the chip signs the 32-byte digest with the slot 0 key; r||s lands in atecc.signature
    if(!atecc.createSignature(digest, 0)){
        Serial.println("ATECC608A: signing failed");
        sigFail++;
        return false;
    }
    toHex(digest, sizeof(digest), digestHex);
    toHex(atecc.signature, 64, sigHex);
    sigOk++;
    return true;
}

void printSecureElementStatus(){
    if(!USE_ATECC608A){
        Serial.println("  ATECC608A     : disabled in config.h");
        return;
    }
    if(!chipFound){
        Serial.println("  ATECC608A     : not found");
        return;
    }
    Serial.printf("  ATECC608A     : serial %s, signing %s\n", serialHex, eccSigning ? "on (slot 0)" : "off");
    if(eccSigning) Serial.printf("  public key    : %s\n", devicePubKeyHex);
    Serial.printf("  signed ok/fail: %lu/%lu\n", (unsigned long)sigOk, (unsigned long)sigFail);
}
