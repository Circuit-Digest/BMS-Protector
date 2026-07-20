/*
 * ESP32 BLE BMS Protector
 * 
 * Hardware-based Security Shield for Battery Management Systems (JBD, Daly, JK)
 * 
 * Copyright (c) 2026 Dharagesh, Circuit Digest
 * 
 * Hardware:
 * - Seeed Studio XIAO ESP32-S3 (or XIAO ESP32-C3 / Generic ESP32)
 * - Supported BLE BMS (JBD / Xiaoxiang, Daly, JK)
 * - 5V Power Supply / Buck Converter connected to Battery Bank
 * 
 * Onboard Pin Connections (Auto-Detected):
 * - XIAO ESP32-S3: GPIO 0 (BOOT Button), GPIO 21 (Onboard User LED)
 * - XIAO ESP32-C3: GPIO 9 (BOOT Button), GPIO 8 (Onboard User LED)
 * - Generic ESP32: GPIO 0 (BOOT Button), GPIO 2 (Onboard User LED)
 * 
 * Features:
 * 1. Active BLE Link-Layer Connection Locking (occupies single BLE slot 24/7)
 * 2. Protocol-Agnostic: Zero application-layer data packets or keep-alives sent
 * 3. WPA2 Wi-Fi Access Point Security (custom password setup)
 * 4. Temporary Release Timer (Web UI or BOOT button toggle)
 * 5. Onboard BOOT Button Factory Reset (>5s hold with rapid LED strobing)
 * 
 * Instructions:
 * 1. Open sketch in Arduino IDE and select "XIAO_ESP32S3" (or your board)
 * 2. Upload sketch to ESP32
 * 3. Connect to "BMS-Shield-Setup" Wi-Fi AP and open http://192.168.4.1
 * 4. Scan for BLE devices, select your BMS, set WPA2 AP password, and click Save
 */

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include "bms_protocols.h"
#include "config_portal.h"
#include "ble_controller.h"

// State Definitions
#define STATE_INIT 0
#define STATE_CONFIG 1
#define STATE_LOCKED 2
#define STATE_RELEASED 3

// Board configurations (Auto-adjust for XIAO ESP32-C3, XIAO ESP32-S3, vs standard ESP32)
#if defined(ESP32) && (defined(ARDUINO_XIAO_ESP32S3) || defined(ARDUINO_ESP32S3_DEV))
  #define BOOT_BUTTON_PIN 0    // Built-in Boot button on XIAO ESP32-S3
  #define STATUS_LED_PIN 21    // Onboard LED on XIAO ESP32-S3
  #define LED_ACTIVE_LOW true  // Low = LED ON on Xiao S3
#elif defined(ESP32) && (defined(ARDUINO_ESP32C3_DEV) || defined(ARDUINO_XIAO_ESP32C3))
  #define BOOT_BUTTON_PIN 9   // Built-in Boot button on XIAO ESP32-C3
  #define STATUS_LED_PIN 8    // Onboard LED on XIAO ESP32-C3
  #define LED_ACTIVE_LOW true // Low = LED ON on Xiao C3
#else
  #define BOOT_BUTTON_PIN 0   // Standard ESP32 BOOT Button
  #define STATUS_LED_PIN 2    // Standard ESP32 Dev Board Built-in LED (GPIO 2)
  #define LED_ACTIVE_LOW false
#endif

// Global State Variables (Accessed by config_portal)
int currentState = STATE_INIT;
String targetBmsMac = "";
int targetBmsBrand = BRAND_JBD;
int releaseDuration = 300; // seconds (5 mins default)
String apPassword = "";    // AP Password WPA2 string

// Internals
static Preferences preferences;
static unsigned long releaseStartMillis = 0;
static unsigned long buttonPressStart = 0;
static bool buttonActive = false;

// LED Control Helper
void setLed(bool on) {
    if (LED_ACTIVE_LOW) {
        digitalWrite(STATUS_LED_PIN, on ? LOW : HIGH);
    } else {
        digitalWrite(STATUS_LED_PIN, on ? HIGH : LOW);
    }
}

// Get Remaining Release Time in Seconds
unsigned long releaseTimeRemaining() {
    if (currentState != STATE_RELEASED) return 0;
    unsigned long elapsed = (millis() - releaseStartMillis) / 1000;
    if (elapsed >= (unsigned long)releaseDuration) return 0;
    return (unsigned long)releaseDuration - elapsed;
}

// Lock BMS active protection mode
void forceLockNow() {
    Serial.println("Action: Locking BMS now.");
    currentState = STATE_LOCKED;
    initBleController();
}

// Release BMS protection temporarily
void forceReleaseNow(int durationSecs) {
    Serial.print("Action: Releasing BMS for ");
    Serial.print(durationSecs);
    Serial.println(" seconds.");
    
    releaseDuration = durationSecs;
    releaseStartMillis = millis();
    currentState = STATE_RELEASED;
    
    disconnectBms();
}

// Erase configuration and reboot
void clearConfigAndReboot() {
    Serial.println("Clearing NVS configuration and restarting...");
    preferences.begin("protector", false);
    preferences.clear();
    preferences.end();
    
    // Quick LED flashes to indicate reset
    for (int i = 0; i < 20; i++) {
        setLed(true);
        delay(50);
        setLed(false);
        delay(50);
    }
    ESP.restart();
}

// LED Animation Handler (Non-blocking)
void handleLedBlinking() {
    static unsigned long lastBlinkMillis = 0;
    static bool ledState = false;
    unsigned long currentMillis = millis();
    
    switch (currentState) {
        case STATE_CONFIG:
            // Double-blink pulse (Wi-Fi AP setup mode)
            // Cycle: 0-100ms ON, 100-200ms OFF, 200-300ms ON, 300-1000ms OFF
            {
                unsigned long phase = currentMillis % 1000;
                if (phase < 100 || (phase >= 200 && phase < 300)) {
                    setLed(true);
                } else {
                    setLed(false);
                }
            }
            break;
            
        case STATE_LOCKED:
            if (isBmsConnected()) {
                // Solid ON when locked and connected
                setLed(true);
            } else {
                // Slow blink (1s on, 1s off) when attempting to reconnect
                if (currentMillis - lastBlinkMillis >= 1000) {
                    ledState = !ledState;
                    setLed(ledState);
                    lastBlinkMillis = currentMillis;
                }
            }
            break;
            
        case STATE_RELEASED:
            // Fast blink (200ms on, 200ms off) to show temporary release
            if (currentMillis - lastBlinkMillis >= 200) {
                ledState = !ledState;
                setLed(ledState);
                lastBlinkMillis = currentMillis;
            }
            break;
            
        default:
            setLed(false);
            break;
    }
}

// Check hardware BOOT button inputs
void handleBootButton() {
    int buttonVal = digitalRead(BOOT_BUTTON_PIN);
    
    if (buttonVal == LOW) { // Button is pressed
        if (!buttonActive) {
            buttonActive = true;
            buttonPressStart = millis();
            Serial.println("BOOT Button pressed down.");
        } else {
            // LED feedback during long hold
            unsigned long holdTime = millis() - buttonPressStart;
            if (holdTime > 5000) {
                // Rapid flicker to alert that factory reset is ready
                setLed((millis() % 100) < 50);
            }
        }
    } 
    else { // Button is released
        if (buttonActive) {
            buttonActive = false;
            unsigned long holdTime = millis() - buttonPressStart;
            Serial.print("BOOT Button released. Held for: ");
            Serial.print(holdTime);
            Serial.println(" ms.");
            
            if (holdTime >= 5000) {
                // Long press: Factory Reset
                clearConfigAndReboot();
            } 
            else if (holdTime >= 50) {
                // Short press: Toggle state (Lock/Release)
                if (currentState == STATE_LOCKED) {
                    Serial.println("Button short press -> Releasing lock.");
                    forceReleaseNow(releaseDuration);
                } 
                else if (currentState == STATE_RELEASED) {
                    Serial.println("Button short press -> Re-locking BMS.");
                    forceLockNow();
                }
            }
        }
    }
}

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n=== BMS BLE Protector Startup ===");
    
    // GPIO Configs
    pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
    pinMode(STATUS_LED_PIN, OUTPUT);
    setLed(false);
    
    // Initialize BLE system right away so it is ready for scanning and client connections
    initBleController();
    
    // Read configuration from Preferences NVS
    preferences.begin("protector", false);
    targetBmsMac = preferences.getString("bms_mac", "");
    targetBmsBrand = preferences.getInt("bms_type", BRAND_JBD);
    releaseDuration = preferences.getInt("rel_time", 300);
    apPassword = preferences.getString("ap_pass", "");
    preferences.end();
    
    if (targetBmsMac.length() == 0) {
        Serial.println("No saved configuration found. Starting in CONFIG mode.");
        currentState = STATE_CONFIG;
        startConfigPortal("BMS-Shield-Setup");
    } else {
        Serial.print("Loaded Config - Target MAC: ");
        Serial.print(targetBmsMac);
        Serial.print(" | Brand: ");
        Serial.print(targetBmsBrand);
        Serial.print(" | Timeout: ");
        Serial.print(releaseDuration);
        Serial.println("s");
        
        currentState = STATE_LOCKED;
        
        // Start Config Web Server also in locked mode so user can connect and release it over Wi-Fi
        // We make the AP name contain part of the target MAC
        String apName = "BMS-Shield-" + targetBmsMac.substring(targetBmsMac.length() - 5);
        apName.replace(":", "");
        
        // Start portal with password if WPA2 key is set (length >= 8)
        if (apPassword.length() >= 8) {
            startConfigPortal(apName.c_str(), apPassword.c_str());
        } else {
            startConfigPortal(apName.c_str());
        }
    }
}

void loop() {
    // Process Captive web server and DNS routing
    handleConfigPortal();
    
    // Hardware button handling
    handleBootButton();
    
    // Status LED animations
    handleLedBlinking();
    
    // Main state machine loop
    switch (currentState) {
        case STATE_CONFIG:
            // Config portal is active, just wait for user to configure
            break;
            
        case STATE_LOCKED:
            // Actively maintain BLE connection to BMS
            handleBleController(targetBmsMac, targetBmsBrand);
            break;
            
        case STATE_RELEASED:
            // Timer checks to automatically re-lock the connection
            if (releaseTimeRemaining() == 0) {
                Serial.println("Release timer expired. Auto-locking BMS...");
                forceLockNow();
            }
            break;
            
        default:
            break;
    }
    
    delay(10); // yields to CPU/RTOS
}
