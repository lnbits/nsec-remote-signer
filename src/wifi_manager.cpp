#include "ui_layout.h"
#include "settings_view.h"
#include "settings_form_view.h"
#include "wifi_manager.h"
#include "ui_updates.h"
#include "wifi_recovery.h"
#include "wifi_credentials.h"
#include <atomic>
#include <WiFi.h>
#include "settings.h"
#include "app.h"

#include "ui.h"
#include "remote_signer.h"

// Import Nostr library components for key derivation
#include "../lib/nostr/nostr.h"

namespace WiFiManager {
    // Connection management
    static std::atomic<uint32_t> wifi_connect_start_time{0};
    static const unsigned long WIFI_CONNECT_TIMEOUT = 10000; // 10 seconds
    static bool wifi_connection_attempted = false;
    static WiFiCredentials credentials;
    static WiFiRecovery recovery;
    static std::atomic<uint32_t> commandRevision{1}, queuedConnect{0};
    static std::atomic<bool> scanActive{false};
    static std::atomic<int> disconnectReason{-1};
    static wifi_event_id_t disconnectEventId = 0;
    static bool disconnectEventRegistered = false;
    static bool queueConnection(bool recoveryAttempt = false);
    
    // Access Point mode
    static bool ap_mode_active = false;
    static String active_ap_password;
    static bool ap_start_pending = false;
    static uint32_t ap_start_time = 0;
    static void finishAPStart();
    static WebServer ap_server(80);
    static DNSServer dns_server;
    static const char* ap_ssid = "Remote-Signer-Portal";
    static const char* ap_ip = "192.168.4.1";
    
    // Task and queue management
    static TaskHandle_t wifi_task_handle = NULL;
    static QueueHandle_t wifi_command_queue = NULL;
    static QueueHandle_t wifi_scan_result_queue = NULL;
    
    // UI elements
    static lv_obj_t* wifi_status_label = NULL;
    static lv_obj_t* main_wifi_status_label = NULL;
    static lv_timer_t* wifi_scan_timer = NULL;
    static uint32_t scan_revision = 0;
    static lv_timer_t* wifi_status_timer = NULL;
    
    // SSID storage for UI
    static std::vector<String> wifi_ssids;
    
    // Status callback
    static wifi_status_callback_t status_callback = nullptr;
    
    // Background operations control
    static bool background_operations_paused = false;
    
    // Preferences instance
    static Preferences preferences;
    
    // WiFi task function - runs on Core 0
    static void wifiTask(void *parameter) {
        Serial.println("WiFi task started");
        while (true) {
            wifi_command_t command{};
            if (xQueueReceive(wifi_command_queue, &command, portMAX_DELAY)) {
                Serial.print("WiFi task received command: ");
                Serial.println(command.type);
                
                switch (command.type) {
                    case WIFI_SCAN: {
                        if (command.revision != commandRevision.load()) break;
                        scanActive = true;
                        Serial.println("Starting WiFi scan...");
                        
                        // Arduino's scan API enables STA without disconnecting an
                        // existing station or disabling AP mode. Scanning is read-only.
                        int n = WiFi.scanNetworks();
                        Serial.print("Scan completed, found ");
                        Serial.print(n);
                        Serial.println(" networks");
                        
                        wifi_scan_result_t result{};
                        result.revision = command.revision;

                        // Check for scan errors (negative return values)
                        if (n < 0) {
                            Serial.print("WiFi scan failed with error code: ");
                            Serial.println(n);
                            Serial.println("Retrying scan in 1 second...");
                            delay(1000);
                            
                            // Retry scan once
                            n = WiFi.scanNetworks();
                            Serial.print("Retry scan found ");
                            Serial.print(n);
                            Serial.println(" networks");
                        }
                        
                        if (n < 0) {
                            Serial.println("Scan failed after retry, returning empty results");
                            result.network_count = 0;
                        } else {
                            result.network_count = (n > 9) ? 9 : n;
                            
                            for (int i = 0; i < result.network_count; i++) {
                                strncpy(result.ssids[i], WiFi.SSID(i).c_str(), 32);
                                result.ssids[i][32] = '\0';
                                result.rssi[i] = WiFi.RSSI(i);
                                result.encrypted[i] = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
                            }
                        }
                        
                        WiFi.scanDelete(); // Results have been copied to the bounded queue.
                        scanActive = false;

                        if (wifi_scan_result_queue != NULL && command.revision == commandRevision.load()) {
                            if (xQueueSend(wifi_scan_result_queue, &result, 0) == pdTRUE) {
                                Serial.println("Scan results sent to queue successfully");
                            } else {
                                Serial.println("Failed to send scan results to queue");
                            }
                        }
                        break;
                    }
                    case WIFI_CONNECT: {
                        if (command.revision == commandRevision.load() &&
                            (!command.recoveryAttempt || WiFi.status() != WL_CONNECTED)) {
                            Serial.println("WiFi: starting connection attempt");
                            WiFi.mode(WIFI_STA);
                            // Clear a stuck association without erasing saved credentials.
                            WiFi.setAutoReconnect(false);
                            WiFi.disconnect(false, false);
                            WiFi.setAutoReconnect(true);
                            // USB-powered signer: avoid modem sleep latency for individual requests.
                            WiFi.setSleep(false);
                            wifi_connect_start_time = millis();
                            WiFi.begin(command.ssid, command.password);
                        }
                        uint32_t revision = command.revision;
                        queuedConnect.compare_exchange_strong(revision, 0);
                        memset(command.password, 0, sizeof(command.password));
                        break;
                    }
                    case WIFI_DISCONNECT:
                        if (command.revision != commandRevision.load()) break;
                        Serial.println("Disconnecting from WiFi...");
                        WiFi.setAutoReconnect(false);
                        WiFi.disconnect(true);
                        break;
                    case WIFI_STOP_SCAN:
                        Serial.println("Stopping WiFi scan...");
                        break;
                }
            }
            // Queue receive already blocks when idle.
        }
    }
    
    // Status checker callback
    static void wifiStatusCheckerCB(lv_timer_t *timer) {
        lv_obj_t* status_label = (lv_obj_t*)timer->user_data;
        if (status_label != wifi_status_label || !lv_obj_is_valid(status_label)) {
            lv_timer_del(timer); wifi_status_timer = nullptr; return;
        }
        int attempts = (int)lv_obj_get_user_data(status_label);
        attempts++;

        if (WiFi.status() == WL_CONNECTED) {
            lv_label_set_text_fmt(status_label, "Connected!\nIP: %s", WiFi.localIP().toString().c_str());
            
            preferences.begin("wifi-creds", false);
            preferences.putString("ssid", credentials.ssid);
            preferences.putString("password", credentials.password);
            preferences.end();
            Serial.println("WiFi credentials saved.");

            lv_timer_del(timer);
            wifi_status_timer = NULL;
            return;
        }

        if (attempts > 30) { // 15-second timeout
            lv_label_set_text(status_label, "Connection failed. Check the password and retry.");
            // The UI timeout must not turn off the radio or stop background recovery.
            lv_timer_del(timer);
            wifi_status_timer = NULL;
            return;
        }

        lv_obj_set_user_data(status_label, (void*)attempts);
    }
    
    // Main status updater callback
    static bool main_status_muted = false;

    static void mainStatusUpdaterCB(lv_timer_t *timer) {
        if (ap_mode_active) {
            if (main_wifi_status_label != NULL && lv_obj_is_valid(main_wifi_status_label)) {
                UIUpdates::statusLabel(main_wifi_status_label, "AP Mode Active", main_status_muted ? 0xAAAAAA : 0x4CAF50);
            }
            // Relay status will be handled by external modules
            return;
        }

        if (main_wifi_status_label != NULL && lv_obj_is_valid(main_wifi_status_label)) {
            if (WiFi.status() == WL_CONNECTED) {
                String status_text = String(LV_SYMBOL_WIFI) + " " + WiFi.SSID();
                UIUpdates::statusLabel(main_wifi_status_label, status_text.c_str(), main_status_muted ? 0xAAAAAA : 0x00FF00);
            } else {
                unsigned long current_time = millis();
                if (queuedConnect.load()) {
                    UIUpdates::statusLabel(main_wifi_status_label, LV_SYMBOL_WIFI " Connecting...", main_status_muted ? 0xAAAAAA : 0x9E9E9E);
                } else if (wifi_connection_attempted && (current_time - wifi_connect_start_time.load() > WIFI_CONNECT_TIMEOUT)) {
                    UIUpdates::statusLabel(main_wifi_status_label, LV_SYMBOL_WIFI " Timeout", main_status_muted ? 0xAAAAAA : 0xFF5722);
                } else if (wifi_connection_attempted) {
                    UIUpdates::statusLabel(main_wifi_status_label, LV_SYMBOL_WIFI " Connecting...", main_status_muted ? 0xAAAAAA : 0x9E9E9E);
                } else {
                    UIUpdates::statusLabel(main_wifi_status_label, LV_SYMBOL_WIFI " Not Connected", main_status_muted ? 0xAAAAAA : 0x9E9E9E);
                }
            }
        }
        
        if (status_callback) {
            status_callback(WiFi.status() == WL_CONNECTED, 
                           WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected");
        }
        
    }
    
    void init() {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        disconnectEventId = WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
            disconnectReason.store(info.wifi_sta_disconnected.reason);
        }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
        disconnectEventRegistered = true;

        // Create queues
        wifi_command_queue = xQueueCreate(10, sizeof(wifi_command_t));
        wifi_scan_result_queue = xQueueCreate(5, sizeof(wifi_scan_result_t));
        
        createTask();
        createStatusTimer();
        
        // Load Bunker URL
        loadBunkerUrl();
        
        // Try to connect to saved WiFi if not in AP mode and background operations aren't paused
        if (!ap_mode_active && !isBackgroundOperationsPaused()) {
            preferences.begin("wifi-creds", true);
            String saved_ssid = preferences.getString("ssid", "");
            String saved_pass = preferences.getString("password", "");
            preferences.end();

            if (saved_ssid.length() > 0) {
                Serial.println("Found saved WiFi credentials.");
                Serial.print("Connecting to ");
                Serial.println(saved_ssid);
                startConnection(saved_ssid.c_str(), saved_pass.c_str());
            }
        } else if (isBackgroundOperationsPaused()) {
            Serial.println("Background operations paused - skipping auto WiFi connection");
        }
    }
    
    void cleanup() {
        recovery.stop(); ++commandRevision;
        if (disconnectEventRegistered) {
            WiFi.removeEvent(disconnectEventId); disconnectEventRegistered = false;
        }
        ap_start_pending = false;
        deleteTask();
        deleteStatusTimer();
        
        if (wifi_command_queue) {
            vQueueDelete(wifi_command_queue);
            wifi_command_queue = NULL;
        }
        
        if (wifi_scan_result_queue) {
            vQueueDelete(wifi_scan_result_queue);
            wifi_scan_result_queue = NULL;
        }
    }
    
#ifdef SIGNER_HARDWARE_TEST
    static uint32_t testReconnectAt=0;
    void testBriefOutage() {disconnect();testReconnectAt=millis()+5000;}
#endif
    void processLoop() {
#ifdef SIGNER_HARDWARE_TEST
        if(testReconnectAt && int32_t(millis()-testReconnectAt)>=0) {
            testReconnectAt=0;startConnection(credentials.ssid,credentials.password);
        }
#endif
        int reason = disconnectReason.exchange(-1);
        if (reason >= 0) Serial.printf("WiFi disconnected: reason=%d status=%d\n", reason, int(WiFi.status()));
        bool suspended = ap_mode_active || ap_start_pending || background_operations_paused || scanActive.load();
        if (recovery.due(millis(), isConnected(), suspended, queuedConnect.load() != 0) && queueConnection(true)) {
            recovery.scheduled(millis());
            wifi_connect_start_time = millis();
            wifi_connection_attempted = true;
            Serial.println("WiFi recovery: retry queued");
        }
        if (ap_start_pending && uint32_t(millis() - ap_start_time) >= 1000) finishAPStart();
        if (isAPModeActive()) {
            dns_server.processNextRequest();
            ap_server.handleClient();
        }
    }
    
    static bool queueConnection(bool recoveryAttempt) {
        if (!wifi_command_queue || !credentials.ssid[0]) return false;
        wifi_command_t command{};
        command.type = WIFI_CONNECT;
        command.recoveryAttempt = recoveryAttempt;
        command.revision = commandRevision.load();
        memcpy(command.ssid, credentials.ssid, sizeof(command.ssid));
        memcpy(command.password, credentials.password, sizeof(command.password));
        queuedConnect = command.revision;
        bool sent = xQueueSend(wifi_command_queue, &command, 0) == pdTRUE;
        memset(command.password, 0, sizeof(command.password));
        if (!sent) queuedConnect = 0;
        return sent;
    }

    void startConnection(const char* ssid, const char* password) {
        credentials.setConnection(ssid, password);
        ++commandRevision; queuedConnect = 0;
        recovery.enable(millis());
        queueConnection();
        wifi_connect_start_time = millis();
        wifi_connection_attempted = true;
    }

    void disconnect() {
        recovery.stop(); ++commandRevision; queuedConnect = 0;
        if (wifi_command_queue) {
            wifi_command_t command{};
            command.type = WIFI_DISCONNECT;
            command.revision = commandRevision.load();
            xQueueSend(wifi_command_queue, &command, 0);
        }
    }

    bool isConnected() {
        return WiFi.status() == WL_CONNECTED;
    }
    
    String getSSID() {
        return WiFi.SSID();
    }
    
    String getLocalIP() {
        return WiFi.localIP().toString();
    }
    
    wl_status_t getStatus() {
        return WiFi.status();
    }
    
    void startScan() {
        if (wifi_scan_timer) {
            if (scan_revision == commandRevision.load()) return;
            lv_timer_del(wifi_scan_timer);
            wifi_scan_timer = nullptr;
        }
        Serial.println("Scanning for WiFi networks...");
        if (UI::getWiFiList()) {
            lv_obj_clean(UI::getWiFiList());
            auto* text = SettingsView::label(UI::getWiFiList(), "Scanning for networks...", true);
            lv_obj_set_width(text, lv_pct(100));
            lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
        }
        
        wifi_command_t command{};
        command.type = WIFI_SCAN;
        command.revision = commandRevision.load();
        scan_revision = command.revision;
        if (!wifi_command_queue || xQueueSend(wifi_command_queue, &command, 0) != pdTRUE) {
            if (UI::getWiFiList()) {
                lv_obj_clean(UI::getWiFiList());
                auto* text = SettingsView::label(UI::getWiFiList(), "Scan unavailable. Tap Scan to retry.", true);
                lv_obj_set_width(text, lv_pct(100));
                lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
            }
            return;
        }

        wifi_scan_timer = lv_timer_create([](lv_timer_t *timer) {
            if (scan_revision != commandRevision.load() || processScanResults()) {
                lv_timer_del(timer);
                wifi_scan_timer = NULL;
            }
        }, 500, NULL);
    }
    
    bool processScanResults() {
        if (wifi_scan_result_queue == NULL) {
            return false;
        }
        
        wifi_scan_result_t result;
        while (xQueueReceive(wifi_scan_result_queue, &result, 0)) {
            if (result.revision != scan_revision) continue;
            Serial.print("Found ");
            Serial.print(result.network_count);
            Serial.println(" networks.");
            
            if (UI::getWiFiList()) {
                lv_obj_clean(UI::getWiFiList());
                
                if (result.network_count == 0) {
                    auto* empty = SettingsView::label(UI::getWiFiList(), "No networks found. Tap Scan to try again.", true);
                    lv_obj_set_width(empty, lv_pct(100));
                    lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
                } else {
                    wifi_ssids.clear();
                    wifi_ssids.reserve(result.network_count);
                    
                    for (int i = 0; i < result.network_count; i++) {
                        String ssid = String(result.ssids[i]);
                        wifi_ssids.push_back(ssid);
                        
                        String detail = String(result.rssi[i]) + " dBm / " +
                            (result.encrypted[i] ? "Secured" : "Open network");
                        auto row = SettingsView::row(UI::getWiFiList(), ssid.c_str(), detail.c_str(),
                            LV_SYMBOL_RIGHT, nullptr, 64);
                        lv_obj_add_flag(row.object, LV_OBJ_FLAG_CLICKABLE);
                        lv_obj_set_style_bg_color(row.object, lv_color_hex(0x282828), LV_STATE_PRESSED);
                        lv_obj_add_event_cb(row.object, connectEventHandler, LV_EVENT_CLICKED, (void*)(uintptr_t)i);

                        if (i % 3 == 0) {
                            delay(1);
                        }
                    }
                }
            }
            return true;
        }
        return false;
    }
      
    void startAPMode() {
        if (ap_mode_active || ap_start_pending) return;
        recovery.stop(); ++commandRevision; queuedConnect = 0;
        RemoteSigner::disconnect();
        Serial.println("Starting Access Point mode...");
        WiFi.disconnect(true);
        ap_start_pending = true;
        ap_start_time = millis();
    }

    static void finishAPStart() {
        ap_start_pending = false;
        WiFi.mode(WIFI_AP);
        
        IPAddress local_IP;
        local_IP.fromString(ap_ip);
        IPAddress gateway(192, 168, 4, 1);
        IPAddress subnet(255, 255, 255, 0);
        
        String password = Settings::getAPPassword();
        bool ap_started = WiFi.softAP(ap_ssid, password.c_str());
        if (!ap_started) {
            Serial.println("Failed to start AP");
            return;
        }
        
        WiFi.softAPConfig(local_IP, gateway, subnet);
        dns_server.start(53, "*", local_IP);
        
        ap_server.on("/", HTTP_GET, handleAPRoot);
        ap_server.on("/config", HTTP_POST, handleAPConfig);
        ap_server.on("/current-config", HTTP_GET, handleCurrentConfig);
        ap_server.onNotFound([]() {
            ap_server.sendHeader("Location", "http://" + String(ap_ip), true);
            ap_server.send(302, "text/plain", "");
        });
        
        ap_server.begin();
        active_ap_password = password;
        ap_mode_active = true;
        
        Serial.println("Access Point started successfully");
        updateSettingsScreenForAPMode();
        
        UI::showMessage("Key and Relay Settings", "Connect to this WiFi hotspot, then open the IP address below to edit the Nostr key and relay.\nSSID: " + String(ap_ssid) + "\nPassword: " + getAPPassword() + "\nIP: " + String(ap_ip));
    }
    
    void stopAPMode() {
        bool wasPending = ap_start_pending;
        ap_start_pending = false;
        if (!ap_mode_active && !wasPending) return;
        if (ap_mode_active) {
            ap_server.close();
            dns_server.stop();
            WiFi.softAPdisconnect(true);
        }
        WiFi.mode(WIFI_STA);
        ap_mode_active = false;
        active_ap_password = "";
        
        Serial.println("Access Point stopped");
        
        // Try to reconnect to saved WiFi
        preferences.begin("wifi-creds", true);
        String saved_ssid = preferences.getString("ssid", "");
        String saved_pass = preferences.getString("password", "");
        preferences.end();

        if (saved_ssid.length() > 0) {
            Serial.println("Attempting to reconnect to saved WiFi: " + saved_ssid);
            startConnection(saved_ssid.c_str(), saved_pass.c_str());
        }
    }
    
    bool isAPModeActive() {
        return ap_mode_active;
    }
    
    String getAPSSID() {
        return String(ap_ssid);
    }
    
    String getAPPassword() {
        return ap_mode_active ? active_ap_password : Settings::getAPPassword();
    }
    
    String getAPIP() {
        return String(ap_ip);
    }
    
    void loadBunkerUrl() {
        preferences.begin("config", true);
        String saved_url = preferences.getString("bunker_url", "");
        preferences.end();
        
        if (saved_url.length() > 0) {
            // Signer configuration loaded separately
            Serial.println("Signer config will be loaded from preferences");
            Serial.println("Loaded Bunker URL from preferences: " + saved_url);
        } else {
            Serial.println("No saved Bunker URL found, using default");
        }
    }
    
    String getBunkerUrl() {
        return RemoteSigner::getBunkerUrl();
    }
    
    void setStatusLabel(lv_obj_t* label) {
        if (label != wifi_status_label && wifi_status_timer) {
            lv_timer_del(wifi_status_timer);
            wifi_status_timer = nullptr;
        }
        wifi_status_label = label;
    }
    
    void setMainStatusLabel(lv_obj_t* label, bool muted) {
        main_status_muted = muted;
        main_wifi_status_label = label;
    }
    
    // Event handlers
    void scanEventHandler(lv_event_t* e) {
        if (e != NULL) {
            lv_event_code_t code = lv_event_get_code(e);
            if (code != LV_EVENT_CLICKED) return;
        }
        startScan();
    }
    
    void connectEventHandler(lv_event_t* e) {
        lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_CLICKED) {
            // Reset activity timer on WiFi network selection
            App::resetActivityTimer();
            
            int index = (int)(uintptr_t)lv_event_get_user_data(e);
            
            if (index < wifi_ssids.size()) {
                const char* ssid = wifi_ssids[index].c_str();
                Serial.print("Selected WiFi network: ");
                Serial.println(ssid);
                UI::createWiFiPasswordScreen(ssid);
            } else {
                Serial.println("Invalid WiFi network index");
            }
        }
    }
    
    void connectWithPassword(lv_obj_t* field, lv_obj_t* keyboard) {
        if (!field || !keyboard || wifi_status_timer) return;
        const char* password = lv_textarea_get_text(field);
        SettingsFormView::hideKeyboard(keyboard);
        if (wifi_status_label) {
            lv_obj_clear_flag(wifi_status_label, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(wifi_status_label, "Connecting...");
            lv_obj_set_user_data(wifi_status_label, (void*)0);
            lv_obj_scroll_to_view_recursive(wifi_status_label, LV_ANIM_OFF);
        }
        startConnection(credentials.selectedSsid, password);
        if (wifi_status_label)
            wifi_status_timer = lv_timer_create(wifiStatusCheckerCB, 500, wifi_status_label);
    }

    void passwordKBEventHandler(lv_event_t* event) {
        if (lv_event_get_code(event) == LV_EVENT_READY) {
            auto* keyboard = lv_event_get_target(event);
            connectWithPassword(lv_keyboard_get_textarea(keyboard), keyboard);
        }
    }

    void passwordBackEventHandler(lv_event_t* e) {
        pauseBackgroundOperations(false);
        UI::loadScreen((UI::screen_state_t)2); // SCREEN_WIFI
    }
    
    void launchAPModeEventHandler(lv_event_t* e) {
        lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_CLICKED) {
            Settings::showPinVerificationScreen();
        }
    }
    
    void exitAPModeEventHandler(lv_event_t* e) {
        lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_CLICKED) {
            Serial.println("Exiting Access Point mode");
            stopAPMode();
            UI::loadScreen((UI::screen_state_t)1); // SCREEN_SETTINGS
        }
    }
    
    void createTask() {
        xTaskCreatePinnedToCore(
            wifiTask,
            "WiFiTask",
            4096,
            NULL,
            1,
            &wifi_task_handle,
            0
        );
    }
    
    void deleteTask() {
        if (wifi_task_handle != NULL) {
            vTaskDelete(wifi_task_handle);
            wifi_task_handle = NULL;
        }
    }
    
    void setSelectedNetwork(const char* ssid) {
        credentials.select(ssid);
    }

    void setStatusCallback(wifi_status_callback_t callback) {
        status_callback = callback;
    }
    
    void createStatusTimer() {
        lv_timer_create(mainStatusUpdaterCB, 1000, NULL);
    }
    
    void deleteStatusTimer() {
        // Timers are automatically cleaned up when objects are deleted
    }
    
    void handleAPRoot() {
        String html = R"(
<!DOCTYPE html>
<html>
<head>
    <title>Nostr Remote Signer Configuration</title>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <style>
        body { font-family: Arial, sans-serif; margin: 20px; background-color: #f5f5f5; }
        .container { max-width: 600px; margin: 0 auto; background: white; padding: 20px; border-radius: 8px; box-shadow: 0 2px 10px rgba(0,0,0,0.1); }
        .form-group { margin-bottom: 20px; }
        label { display: block; margin-bottom: 5px; font-weight: bold; color: #333; }
        input[type="text"], input[type="password"], textarea { width: 100%; padding: 10px; border: 1px solid #ddd; border-radius: 4px; font-size: 14px; }
        textarea { height: 60px; resize: vertical; }
        button { background-color: #4CAF50; color: white; padding: 12px 24px; border: none; border-radius: 4px; cursor: pointer; font-size: 16px; }
        button:hover { background-color: #45a049; }
        .info { background-color: #e7f3ff; padding: 15px; border-radius: 4px; margin-bottom: 20px; word-wrap: break-word; }
        .warning { background-color: #fff3cd; border: 1px solid #ffeaa7; padding: 15px; border-radius: 4px; margin-bottom: 20px; }
        .generate-btn { background-color: #2196F3; margin-left: 10px; padding: 8px 16px; font-size: 14px; }
        .generate-btn:hover { background-color: #1976D2; }
        .form-row { display: flex; align-items: end; gap: 10px; }
        .form-row input { flex: 1; }
        h1 { color: #333; text-align: center; }
        .subtitle { text-align: center; color: #666; margin-bottom: 30px; }
        .current-config { font-family: monospace; font-size: 12px; }
    </style>
</head>
<body>
    <div class="container">
        <h1>🔐 Nostr Remote Signer</h1>
        <p class="subtitle">Configure your device to act as a secure remote signer for Nostr applications</p>
        
        <div class="warning">
            <strong>⚠️ Security Notice:</strong> Your private key will be stored securely on this device. Never share it with anyone or enter it on untrusted websites.
        </div>
        
        <div class="info">
            <strong>Current Bunker URL:</strong><br>
            <span id="current-url" class="current-config">Loading...</span>
        </div>
        
        <form action="/config" method="post">
            <div class="form-group">
                <label for="private_key">Nostr Private Key (64-character hex):</label>
                <input type="password" id="private_key" name="private_key" placeholder="64-character hex private key" required value="{{private_key}}">
                <small style="color: #666;">Enter your Nostr private key as 64 hex characters</small>
            </div>
            
            <div class="form-group">
                <label for="relay_url">Nostr Relay URL:</label>
                <input type="text" id="relay_url" name="relay_url" placeholder="wss://relay.nostrconnect.com" required value="{{relay_url}}">
                <small style="color: #666;">WebSocket URL of the Nostr relay to connect to</small>
            </div>
            
            <div class="form-group">
                <label for="public_key">Public Key (readonly):</label>
                <input type="text" id="public_key" name="public_key" readonly style="background-color: #f8f9fa;">
                <small style="color: #666;">This will be automatically calculated from your private key</small>
            </div>
            
            <button type="submit" style="width: 100%;">Save Configuration</button>
        </form>
    </div>
</body>
</html>
        )";
        // now fill in current values
        String currentRelay = RemoteSigner::getRelayUrl();
        String currentPrivateKey = RemoteSigner::getPrivateKey();
        if (currentPrivateKey.length() > 0) {
            html.replace("{{private_key}}", currentPrivateKey);
        }
        if (currentRelay.length() > 0) {
            html.replace("{{relay_url}}", currentRelay);
        } else {
            html.replace("{{relay_url}}", "wss://relay.nostrconnect.com");
        }

        ap_server.send(200, "text/html", html);
    }
    
    void handleAPConfig() {
        if (!ap_server.hasArg("private_key") || !ap_server.hasArg("relay_url")) {
            ap_server.send(400, "text/plain", "Missing required parameters");
            return;
        }
        
        String privateKey = ap_server.arg("private_key");
        String relayUrl = ap_server.arg("relay_url");
        
        Serial.println("Configuring Remote Signer...");
        Serial.println("Private Key length: " + String(privateKey.length()));
        Serial.println("Relay URL: " + relayUrl);
        
        // Validate private key format
        if (privateKey.length() != 64 && !privateKey.startsWith("nsec1")) {
            ap_server.send(400, "text/plain", "Invalid private key format");
            return;
        }
        
        // Convert nsec to hex if needed
        String privateKeyHex = privateKey;
        if (privateKey.startsWith("nsec1")) {
            // TODO: Add nsec to hex conversion if needed
            Serial.println("WARNING: nsec format not yet supported, use hex format");
            ap_server.send(400, "text/plain", "Please use hex format for private key");
            return;
        }
        
        // Derive public key using nostr library
        String publicKeyHex = "";
        try {
            int byteSize = 32;
            byte privateKeyBytes[byteSize];
            fromHex(privateKeyHex, privateKeyBytes, byteSize);
            PrivateKey privKey(privateKeyBytes);
            PublicKey pub = privKey.publicKey();
            publicKeyHex = pub.toString();
            // remove leading 2 bytes from public key
            publicKeyHex = publicKeyHex.substring(2);
            Serial.println("Derived public key: " + publicKeyHex);
        } catch (...) {
            Serial.println("ERROR: Failed to derive public key");
            ap_server.send(400, "text/plain", "Invalid private key - could not derive public key");
            return;
        }
        
        // Save configuration to RemoteSigner
        RemoteSigner::setRelayUrl(relayUrl);
        RemoteSigner::setPrivateKey(privateKeyHex);
        
        // Save to preferences
        Preferences prefs;
        prefs.begin("signer", false);
        prefs.putString("private_key", privateKeyHex);
        prefs.putString("public_key", publicKeyHex);
        prefs.putString("relay_url", relayUrl);
        prefs.end();
        
        Serial.println("Remote Signer configuration saved successfully");
        
        String html = R"(
<!DOCTYPE html>
<html>
<head>
    <title>Configuration Saved</title>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <style>
        body { font-family: Arial, sans-serif; margin: 20px; text-align: center; background-color: #f5f5f5; }
        .container { max-width: 500px; margin: 0 auto; background: white; padding: 30px; border-radius: 8px; box-shadow: 0 2px 10px rgba(0,0,0,0.1); }
        .success { color: #4CAF50; font-size: 24px; margin: 20px 0; }
        .info { background-color: #e7f3ff; padding: 15px; border-radius: 4px; margin: 20px 0; }
        .back-btn { background-color: #2196F3; color: white; padding: 12px 24px; text-decoration: none; border-radius: 4px; display: inline-block; margin-top: 20px; }
        .config-item { margin: 10px 0; text-align: left; }
        .config-label { font-weight: bold; color: #333; }
        .config-value { font-family: monospace; font-size: 12px; word-break: break-all; color: #666; }
    </style>
</head>
<body>
    <div class="container">
        <div class="success">✓ Configuration saved successfully!</div>
        
        <div class="info">
            <div class="config-item">
                <div class="config-label">Public Key:</div>
                <div class="config-value">)" + publicKeyHex + R"(</div>
            </div>
            <div class="config-item">
                <div class="config-label">Relay:</div>
                <div class="config-value">)" + relayUrl + R"(</div>
            </div>
        </div>
        
        <p>Your remote signer is now configured and ready to use.</p>
        <a href="/" class="back-btn">Back to Configuration</a>
    </div>
</body>
</html>
        )";
        
        ap_server.send(200, "text/html", html);
    }
    
    void handleCurrentConfig() {
        String response = "{";
        response += "\"bunker_url\":\"" + RemoteSigner::getBunkerUrl() + "\",";
        response += "\"relay_url\":\"" + RemoteSigner::getRelayUrl() + "\",";
        response += "\"public_key\":\"" + RemoteSigner::getPublicKey() + "\",";
        response += "\"private_key\":\"";
        response += (RemoteSigner::getPrivateKey().length() > 0 ? "configured" : "");
        response += "\"";
        response += "}";
        
        ap_server.send(200, "application/json", response);
    }
    
    void updateSettingsScreenForAPMode() {
        UI::loadScreen((UI::screen_state_t)1); // SCREEN_SETTINGS
    }
    
    void pauseBackgroundOperations(bool pause) {
        if (background_operations_paused && !pause) recovery.resume();
        background_operations_paused = pause;
        Serial.println("WiFiManager background operations " + String(pause ? "paused" : "resumed"));
    }
    
    bool isBackgroundOperationsPaused() {
        return background_operations_paused;
    }
}