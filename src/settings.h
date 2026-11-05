#pragma once

#include <Arduino.h>
#include "device_settings.h"
#include <Preferences.h>
#include <lvgl.h>

namespace Settings {
    // Initialization and cleanup
    void init();
    void cleanup();
        
    // Bunker configuration
    String getBunkerUrl();
    void setBunkerUrl(const String& url);
    
    // PIN management
    void setCurrentPin(const String& pin);
    bool verifyPin(const String& pin);
    
    // Persistence
    void loadFromPreferences();
    
    // PIN management UI
    void showPinManagementScreen();
    void hidePinManagementScreen();
    void showPinVerificationScreen(bool forClients = false);
    void showPinVerificationScreenForQR();
    
    // Configuration management
    void resetToDefaults();
    void pinCurrentKBEventHandler(lv_event_t *e);
    void pinNewKBEventHandler(lv_event_t *e);
    void pinVerifyKBEventHandler(lv_event_t *e);
    void pinSaveEventHandler(lv_event_t *e);
    void pinCancelEventHandler(lv_event_t *e);
    void pinVerificationKBEventHandler(lv_event_t *e);
    void pinVerificationCancelEventHandler(lv_event_t *e);
    void pinVerificationQRKBEventHandler(lv_event_t *e);
    void pinVerificationQRCancelEventHandler(lv_event_t *e);
    void cleanupPinVerificationQRKeyboard();
    
}
