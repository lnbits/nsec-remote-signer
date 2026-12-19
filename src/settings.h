#pragma once

#include <Arduino.h>
#include "device_settings.h"
#include "pin_settings.h"
#include <Preferences.h>
#include <lvgl.h>

namespace Settings {
    // Initialization and cleanup
    void init();
    void cleanup();
        
    // Bunker configuration
    String getBunkerUrl();
    void setBunkerUrl(const String& url);
    
    // Persistence
    void loadFromPreferences();
    
    // PIN management UI
    void showInitialPinSetup();
    void showPinManagementScreen();
    void hidePinManagementScreen();
    void showPinVerificationScreen(bool forClients = false);
    void showPinVerificationScreenForQR();
    
    // Configuration management
    void resetToDefaults();
    void cleanupPinVerificationQRKeyboard();
    
}
