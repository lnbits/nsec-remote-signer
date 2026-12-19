#include "ui_layout.h"
#include "settings_view.h"
#include "settings_form_view.h"
#include "wifi_manager.h"
#include "ui_updates.h"
#include "wifi_recovery.h"
#include "wifi_scan.h"
#include "wifi_credentials.h"
#include <atomic>
#include <WiFi.h>
#include "settings.h"
#include "app.h"

#include "ui.h"
#include "remote_signer.h"

#include "config_portal.h"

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
                        
                        const int n = scanWithRetry();
                        Serial.printf("WiFi scan: result=%d\n", n);
                        wifi_scan_result_t result{};
                        result.revision = command.revision;
                        result.network_count = (n > 9) ? 9 : n;
                        for (int i = 0; i < result.network_count; i++) {
                            strncpy(result.ssids[i], WiFi.SSID(i).c_str(), 32);
                            result.ssids[i][32] = '\0';
                            result.rssi[i] = WiFi.RSSI(i);
                            result.encrypted[i] = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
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
        if (WiFi.mode(WIFI_STA) && !Settings::ensureAPPassword())
            Serial.println("AP password unavailable");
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
            if (UI::getWiFiList()) {
                lv_obj_clean(UI::getWiFiList());
                wifi_ssids.clear();
                
                if (const char* message = scanMessage(result.network_count)) {
                    auto* empty = SettingsView::label(UI::getWiFiList(), message, true);
                    lv_obj_set_width(empty, lv_pct(100));
                    lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
                } else {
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
                    Serial.printf("WiFi scan: displayed=%d\n", result.network_count);
                }
            }
            return true;
        }
        return false;
    }
      
    void startAPMode() {
        if (ap_mode_active) {
            // A second PIN-verified visit should keep the current hotspot running.
            UI::loadScreen(UI::SCREEN_KEY_RELAY);
            return;
        }
        if (ap_start_pending) return;
        if (Settings::pinState() != Settings::PinState::Ready ||
            !WiFi.mode(WIFI_STA) || !Settings::ensureAPPassword()) {
            UI::showErrorToast("Could not load AP password");
            return;
        }
        recovery.stop(); ++commandRevision; queuedConnect = 0;
        RemoteSigner::disconnect();
        // The AP status timer skips station notifications. Record the loss
        // now so leaving the portal always restarts the configured relays.
        App::notifyWiFiStatusChanged(false);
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
        bool ap_started = password.length() >= 8 && password.length() <= 63 &&
                          WiFi.softAP(ap_ssid, password.c_str());
        if (!ap_started) {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
            UI::showErrorToast("Failed to start AP");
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
        UI::loadScreen(UI::SCREEN_KEY_RELAY);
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
            UI::loadScreen(UI::SCREEN_SETTINGS);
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
    
    static void sendPortalPage(ConfigPortal::Page view) {
        const auto page = ConfigPortal::page(RemoteSigner::getRelays(),
            RemoteSigner::getUserPublicKey().c_str(), RemoteSigner::getBunkerUrl().c_str(), view);
        ap_server.sendHeader("Cache-Control", "no-store");
        ap_server.send(200, ConfigPortal::HTML_TYPE, page.c_str());
    }

    void handleAPRoot() {
        sendPortalPage(ap_server.arg("defaults") == "1" ? ConfigPortal::Page::Defaults : ConfigPortal::Page::Edit);
    }

    void handleAPConfig() {
        if (!ap_server.hasArg("private_key") || !ap_server.hasArg("relay_url")) {
            ap_server.send(400, "text/plain", "Missing configuration fields.");
            return;
        }
        Nostr::RelayPool pool;
        for (unsigned i = 0; i < Relay::MAX_RELAYS; ++i) {
            String url = ap_server.arg(ConfigPortal::FIELDS[i]);
            url.trim();
            if (i && url.isEmpty()) continue;
            if (!Relay::add(pool, url.c_str(), url.length())) {
                ap_server.send(400, "text/plain", "Use distinct wss:// relay URLs of up to 192 characters each.");
                return;
            }
        }
        String key = ap_server.arg("private_key");
        key.toLowerCase();
        switch (RemoteSigner::saveConfiguration(pool, key)) {
        case RemoteSigner::SaveResult::InvalidKey:
            ap_server.send(400, "text/plain", "Enter a valid 64-character hex private key.");
            break;
        case RemoteSigner::SaveResult::StorageError:
            ap_server.send(500, "text/plain", "Could not save signer configuration.");
            break;
        case RemoteSigner::SaveResult::Saved:
            sendPortalPage(ConfigPortal::Page::Saved);
            break;
        }
    }

    void handleCurrentConfig() {
        const String bunker = RemoteSigner::getBunkerUrl();
        const auto& relays = RemoteSigner::getRelays();
        const String user = RemoteSigner::getUserPublicKey();
        StaticJsonDocument<JSON_OBJECT_SIZE(5) + JSON_ARRAY_SIZE(Relay::MAX_RELAYS)> doc;
        doc["bunker_url"] = bunker.c_str();
        doc["relay_url"] = relays.count() ? relays.url(0) : ""; // Legacy clients.
        auto list = doc.createNestedArray("relays");
        for (unsigned i = 0; i < relays.count(); ++i) list.add(relays.url(i));
        doc["public_key"] = user.c_str();
        doc["private_key"] = user.isEmpty() ? "" : "configured";
        String response;
        serializeJson(doc, response);
        ap_server.sendHeader("Cache-Control", "no-store");
        ap_server.send(200, "application/json; charset=utf-8", response);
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
