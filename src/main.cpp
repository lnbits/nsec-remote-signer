/**
 * @file main.cpp
 * @brief Main application entry point for Remote Nostr Signer
 * 
 * Coordinates the application and LVGL loop. WiFi tasks, queues and status
 * timers are owned by WiFiManager.
 * 
 * @author BlackCoffee bc@lnbits.com
 * @version 1.0.0
 * @date 07-2025
 */

// ArduinoGFX is now included via display.h
#include <Arduino.h>
#include <lvgl.h>
#include "app.h"

// Import Nostr library for memory initialization
#include "../lib/nostr/nostr.h"
#include "../lib/nostr/bounded_json.h"

// Bounded JSON capacity is allocated on demand, not reserved at startup.
#define EVENT_NOTE_SIZE nostr::json::MAX_ENVELOPE_CAPACITY
#define ENCRYPTED_MESSAGE_BIN_SIZE 100000
    

void setup(void)
{
    Serial.begin(115200);
    Serial.println("=== Remote Nostr Signer Starting ===");
    // Initialize PSRAM memory space for Nostr operations to prevent heap fragmentation
    Serial.println("Initializing Nostr memory space...");
    nostr::initMemorySpace(EVENT_NOTE_SIZE, ENCRYPTED_MESSAGE_BIN_SIZE);
    Serial.println("Nostr memory space initialized");
    
    // Initialize all application modules through the App coordinator
    App::init();
    
    Serial.println("=== Setup Complete ===");
}

void loop(void)
{
    lv_timer_handler();
    
    App::run();
    
    delay(5);
}
