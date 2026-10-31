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
#ifdef SIGNER_HARDWARE_TEST
#include "remote_signer.h"
#include <esp_timer.h>
#endif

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
#ifdef SIGNER_HARDWARE_TEST
    static int64_t previous=0,maxGap=0;int64_t now=esp_timer_get_time();
    if(previous && now-previous>maxGap)maxGap=now-previous;previous=now;
    if(Serial.available()) {
        char c=Serial.read();RemoteSigner::hardwareTestCommand(c);
        if(c=='t') {Serial.printf("TEST,loop_max_us,%lld\n",maxGap);maxGap=0;}
    }
#endif
    lv_timer_handler();
    
    App::run();
    
    delay(5);
}
