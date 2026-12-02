#include <Arduino.h>
#include <Preferences.h>
#include "credentials.h"
#include "network.h"
#include "secure_element.h"

Credentials creds;

static Preferences prefs;
static constexpr const char* NVS_NAMESPACE = "pilldispenser"; // max 15 characters
static constexpr size_t MAX_LINE_LEN = 128;

// ============================================================================================
// NVS storage
// ============================================================================================

// Loads credentials from NVS into creds. Returns true if the required ones are present
// (the WiFi password may be empty for an open network, the MQTT password for a passwordless user).
static bool loadCredentials(){
    // read-only; fails if nothing was ever saved, in which case creds stays empty
    if(prefs.begin(NVS_NAMESPACE, true)){
        creds.wifiSsid = prefs.getString("wifi_ssid", "");
        creds.wifiPass = prefs.getString("wifi_pass", "");
        creds.mqttHost = prefs.getString("mqtt_host", "");
        creds.mqttUser = prefs.getString("mqtt_user", "");
        creds.mqttPass = prefs.getString("mqtt_pass", "");
        prefs.end();
    }
    return creds.wifiSsid.length() > 0 && creds.mqttHost.length() > 0 && creds.mqttUser.length() > 0;
}

static bool saveCredentials(){
    if(!prefs.begin(NVS_NAMESPACE, false)) return false;
    // putString returns the bytes written, 0 on failure (an empty value also writes 0 bytes, so only check required ones)
    bool ok = prefs.putString("wifi_ssid", creds.wifiSsid) > 0;
    prefs.putString("wifi_pass", creds.wifiPass);
    ok = prefs.putString("mqtt_host", creds.mqttHost) > 0 && ok;
    ok = prefs.putString("mqtt_user", creds.mqttUser) > 0 && ok;
    prefs.putString("mqtt_pass", creds.mqttPass);
    prefs.end();
    return ok;
}

static void forgetCredentials(){
    if(prefs.begin(NVS_NAMESPACE, false)){
        prefs.clear();
        prefs.end();
    }
    creds = Credentials();
    Serial.println("Credentials erased from flash.");
}

static String masked(const String& secret){
    return secret.length() == 0 ? String("(none)") : String("********");
}

static void printCredentials(){
    Serial.printf("  WiFi SSID     : %s\n", creds.wifiSsid.c_str());
    Serial.printf("  WiFi password : %s\n", masked(creds.wifiPass).c_str());
    Serial.printf("  MQTT host     : %s\n", creds.mqttHost.c_str());
    Serial.printf("  MQTT username : %s\n", creds.mqttUser.c_str());
    Serial.printf("  MQTT password : %s\n", masked(creds.mqttPass).c_str());
}

// ============================================================================================
// Serial input
// ============================================================================================

// Feeds one received character into line. Echoes it back (as '*' when secret), handles backspace,
// and accepts \n, \r or \r\n line endings so any serial monitor setting works.
// Returns true when the line is complete.
static bool feedChar(String& line, char c, bool secret){
    static bool lastWasCR = false;
    if(c == '\n' && lastWasCR){ // second half of \r\n: the line already ended on \r
        lastWasCR = false;
        return false;
    }
    lastWasCR = (c == '\r');
    if(c == '\r' || c == '\n'){
        Serial.println();
        return true;
    }
    if(c == '\b' || c == 0x7f){
        if(line.length() > 0){
            line.remove(line.length() - 1);
            Serial.print("\b \b");
        }
        return false;
    }
    if(c < 0x20 || line.length() >= MAX_LINE_LEN) return false; // ignore other control chars / overflow
    line += c;
    Serial.print(secret ? '*' : c);
    return false;
}

// Blocks until a line is entered. timeoutMs = 0 waits forever; on timeout returns whatever was typed.
static String readLine(bool secret, unsigned long timeoutMs = 0){
    String line;
    unsigned long start = millis();
    while(timeoutMs == 0 || millis() - start < timeoutMs){
        while(Serial.available()){
            if(feedChar(line, (char)Serial.read(), secret)) return line;
        }
        delay(10);
    }
    return line;
}

// Prompts for one value. Pressing Enter keeps the current value, if there is one.
static String ask(const char* prompt, const String& current, bool secret){
    Serial.print(prompt);
    if(current.length() > 0){
        if(secret) Serial.print(" [Enter keeps the saved one]");
        else       Serial.printf(" [Enter keeps \"%s\"]", current.c_str());
    }
    Serial.print(": ");
    String value = readLine(secret);
    if(!secret) value.trim(); // passwords may legitimately start or end with spaces
    return value.length() > 0 ? value : current;
}

// Turns "mqtts://host:8883/" into "host".
static String cleanHost(String host){
    host.trim();
    int scheme = host.indexOf("://");
    if(scheme >= 0) host = host.substring(scheme + 3);
    int slash = host.indexOf('/');
    if(slash >= 0) host = host.substring(0, slash);
    int colon = host.indexOf(':');
    if(colon >= 0) host = host.substring(0, colon);
    return host;
}

// Asks for every value over serial and saves them. Blocks until valid values are entered.
static void runProvisioning(){
    Serial.println();
    Serial.println("=== Provisioning ===");
    Serial.println("Values are stored in this board's flash, never in the source code.");
    Serial.println("Type each value and press Enter.");

    while(true){
        creds.wifiSsid = ask("WiFi SSID", creds.wifiSsid, false);
        if(creds.wifiSsid.length() > 0 && creds.wifiSsid.length() <= 32) break;
        Serial.println("  SSID must be 1-32 characters.");
    }
    while(true){
        String pass = ask("WiFi password (type - for an open network)", creds.wifiPass, true);
        if(pass == "-") pass = "";
        if(pass.length() == 0 || (pass.length() >= 8 && pass.length() <= 63)){
            creds.wifiPass = pass;
            break;
        }
        Serial.println("  WPA2 passwords are 8-63 characters.");
        creds.wifiPass = ""; // don't offer an invalid value as the default
    }
    do {
        creds.mqttHost = cleanHost(ask("MQTT broker host (e.g. abc123.ala.us-east-1.emqxsl.com)", creds.mqttHost, false));
    } while(creds.mqttHost.length() == 0);
    do {
        creds.mqttUser = ask("MQTT username", creds.mqttUser, false);
    } while(creds.mqttUser.length() == 0);
    creds.mqttPass = ask("MQTT password", creds.mqttPass, true);

    if(saveCredentials()){
        Serial.println("Saved to flash:");
    } else {
        Serial.println("ERROR: could not save to flash, these will be lost on reset:");
    }
    printCredentials();
    Serial.println("Tip: type FORGET to erase them (do this before giving the device away).");
}

// ============================================================================================
// Public API
// ============================================================================================

void setupCredentials(unsigned long windowMs){
    Serial.printf("Type PROVISION (new credentials) or FORGET (erase saved ones) within %lu s...\n", windowMs / 1000);
    String cmd = readLine(false, windowMs);
    cmd.trim();
    cmd.toUpperCase();
    if(cmd.length() > 0 && cmd != "PROVISION" && cmd != "FORGET"){
        Serial.printf("Unknown command \"%s\", continuing\n", cmd.c_str());
    }
    if(cmd == "FORGET") forgetCredentials();

    bool haveCreds = loadCredentials();
    if(cmd == "PROVISION" || !haveCreds){
        if(!haveCreds) Serial.println("No credentials saved yet.");
        runProvisioning();
    } else {
        Serial.println("Credentials loaded from flash:");
        printCredentials();
    }
}

static void printHelp(){
    Serial.println("Commands: HELP | STATUS | PUBKEY | PROVISION (new credentials, reboots) | FORGET (erase credentials, reboots)");
}

static void handleCommand(String line){
    line.trim();
    line.toUpperCase();
    if(line.length() == 0) return;
    if(line == "HELP"){ printHelp(); return; }
    if(line == "STATUS"){
        printCredentials();
        printNetworkStatus();
        printSecureElementStatus();
        return;
    }
    if(line == "PUBKEY"){
        if(!secureElementReady()){ Serial.println("No device key (ATECC608A missing or not provisioned)"); return; }
        Serial.println(devicePublicKeyHex());
        return;
    }
    if(line == "PROVISION"){
        networkGoOffline();
        runProvisioning();
        Serial.println("Rebooting...");
        // delay(100); // let serial drain
        Serial.flush();
        ESP.restart();
    }
    if(line == "FORGET"){
        networkGoOffline();
        forgetCredentials();
        Serial.println("Rebooting...");
        // delay(100);
        Serial.flush();
        ESP.restart();
    }
    Serial.println("Unknown command. Type HELP");
}

void pollConsole(){
    static String line;
    while(Serial.available()){
        if(feedChar(line, (char)Serial.read(), false)){
            handleCommand(line);
            line = "";
        }
    }
}
