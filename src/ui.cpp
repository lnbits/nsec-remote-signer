#include <Arduino.h>
#include <time.h>
#include <vector>
#include <functional>

#include "ui.h"
#include "pin_keypad.h"
#include "settings.h"
#include "wifi_manager.h"
#include "display.h"
#include "remote_signer.h"
#include "app.h"
#include "ui_layout.h"
#include "settings_view.h"
#include "settings_actions.h"
#include "client_detail_view.h"
#include "client_policy.h"
#include "device_info_view.h"

// Forward declarations for external functions
extern lv_obj_t* wifi_list;

namespace UI {
    // Font definitions
    const lv_font_t* Fonts::FONT_DEFAULT = &lv_font_montserrat_14;
    const lv_font_t* Fonts::FONT_LARGE = &lv_font_montserrat_16;
    const lv_font_t* Fonts::FONT_XLARGE = &lv_font_montserrat_24;
    const lv_font_t* Fonts::FONT_SMALL = &lv_font_montserrat_12;
    
    // Current screen state
    static screen_state_t current_screen = SCREEN_SIGNER_STATUS;
    
    // Global UI elements
    static lv_obj_t* display_label = NULL;
    static lv_obj_t* wifi_list = NULL;
    static lv_obj_t* qr_canvas = NULL;
    static lv_obj_t* invoice_label = NULL;
    static lv_obj_t* invoice_spinner = NULL;
    static lv_obj_t* main_wifi_status_label = NULL;
    
    // Signed events list
    static constexpr size_t MAX_SIGNED_EVENTS = 20;
    static std::vector<SignedEvent> signed_events;
    static lv_obj_t* signed_events_list = NULL;
    
    // Invoice overlay elements
    static lv_obj_t* invoice_overlay = NULL;
    static lv_obj_t* invoice_amount_label = NULL;
    static bool invoice_processing = false;
    
    // Settings screen elements
    static lv_obj_t* ap_password_textarea = NULL;
    
    static lv_obj_t* rotation_value_label = NULL;

    static String editingClient;
    static lv_obj_t *clientAuto = nullptr, *clientKinds = nullptr, *clientAutomaticKinds = nullptr;

    // Signing modal elements
    static lv_obj_t* signing_modal = NULL;
    static lv_obj_t* signing_modal_label = NULL;
    static lv_obj_t* signing_modal_spinner = NULL;
    
    // Toast notification elements
    static lv_obj_t* toast_container = NULL;
    static lv_obj_t* toast_label = NULL;
    static lv_timer_t* toast_timer = NULL;
    
    void init() {
        // UI is initialized through Display::init()
        // This function can be used for additional UI setup
        signed_events.reserve(MAX_SIGNED_EVENTS);
        current_screen = SCREEN_SIGNER_STATUS;
        loadScreen(SCREEN_SIGNER_STATUS);
    }
    
    void cleanup() {
        cleanupGlobalPointers();
    }
    
    void cleanupGlobalPointers() {
        WiFiManager::setMainStatusLabel(nullptr);
        RemoteSigner::setStatusLabel(nullptr);
        display_label = NULL;
        wifi_list = NULL;
        qr_canvas = NULL;
        invoice_label = NULL;
        invoice_spinner = NULL;
        main_wifi_status_label = NULL;
        invoice_overlay = NULL;
        invoice_amount_label = NULL;
        ap_password_textarea = NULL;
        rotation_value_label = NULL;
        clientAuto = nullptr;
        clientKinds = nullptr;
        clientAutomaticKinds = nullptr;
        toast_container = NULL;
        toast_label = NULL;
        if (toast_timer) {
            lv_timer_del(toast_timer);
            toast_timer = NULL;
        }
        signed_events_list = NULL;
        signing_modal = NULL;
        signing_modal_label = NULL;
        signing_modal_spinner = NULL;
    }
    
    void loadScreen(screen_state_t screen) {
        current_screen = screen;

        // Use smoother screen clearing
        lv_obj_clean(lv_scr_act());
        cleanupGlobalPointers();

        switch (screen) {
            case SCREEN_SIGNER_STATUS:
                createSignerStatusScreen();
                break;
            case SCREEN_CLIENTS:
                createClientsScreen();
                break;
            case SCREEN_SETTINGS:
                createSettingsScreen();
                break;
            case SCREEN_WIFI:
                createWiFiScreen();
                break;
            case SCREEN_WIFI_PASSWORD:
                // This is handled by createWiFiPasswordScreen(ssid)
                break;
            case SCREEN_SETTINGS_SUB:
                createSettingsSubScreen();
                break;
            case SCREEN_AP_PASSWORD:
                createAPPasswordScreen();
                break;
            case SCREEN_INFO:
                createInfoScreen();
                break;
        }
    }

    /**
     * @brief Get a human-readable description of the event kind.
     * @param eventKind The kind of the event as a string.
     * @return A human-readable description of the event kind.
     */
    String getReadableEventKind(String eventKind) {
        if(eventKind == "0") return "Metadata";
        if(eventKind == "1") return "Note";
        if(eventKind == "2") return "Recommend Relay";
        if(eventKind == "3") return "Updated Follows";
        if(eventKind == "4") return "Encrypted DM";
        if(eventKind == "5") return "Event Deletion";
        if(eventKind == "6") return "Repost";
        if(eventKind == "7") return "Reaction";
        if(eventKind == "8") return "Badge Award";
        if(eventKind == "21") return "Video Event";
        if(eventKind == "44") return "Encrypted DM";
        if(eventKind == "9734") return "Zap Request";
        //10012 favorite relays
        if(eventKind == "10012") return "Favorite Relays List";
        if (eventKind == "9735") return "Zap";
        if (eventKind == "27235") return "HTTP Authentication";
        if (eventKind == "22242") return "Relay Authentication";
        if (eventKind == "30023") return "Long-form Content";
        if (eventKind == "30024") return "Draft Lon-form Content";
        if(eventKind == "30078") return "Application-specific Data";
        {
            /* code */
        }


        return "Kind " + eventKind;

    }
    
    void createSignerStatusScreen() {
        // Set black background for the main screen
        lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);

        lv_obj_t* dashboard = lv_obj_create(lv_scr_act());
        lv_obj_set_size(dashboard, lv_pct(100), lv_pct(100));
        Layout::column(dashboard, 10);
        lv_obj_set_style_bg_color(dashboard, lv_color_hex(Colors::BACKGROUND), 0);
        lv_obj_set_style_border_width(dashboard, 0, 0);
        lv_obj_clear_flag(dashboard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* status = lv_obj_create(dashboard);
        Layout::row(status, 24);

        // Status Bar
        main_wifi_status_label = lv_label_create(status);
        lv_obj_set_width(main_wifi_status_label, lv_pct(48));
        lv_label_set_long_mode(main_wifi_status_label, LV_LABEL_LONG_DOT);
        lv_label_set_text(main_wifi_status_label, LV_SYMBOL_WIFI " Not Connected");
        lv_obj_set_style_text_color(main_wifi_status_label, lv_color_hex(0x9E9E9E), 0);

        // Relay status label
        lv_obj_t* relay_status_label = lv_label_create(status);
        lv_obj_set_width(relay_status_label, lv_pct(48));
        lv_label_set_long_mode(relay_status_label, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(relay_status_label, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_text(relay_status_label, "Relay: Disconnected");
        lv_obj_set_style_text_color(relay_status_label, lv_color_hex(0x9E9E9E), 0);

        // Set reference for RemoteSigner module to update
        RemoteSigner::setStatusLabel(relay_status_label);

        // Main title
        lv_obj_t *title_label = lv_label_create(dashboard);
        lv_label_set_text(title_label, "Remote Nostr Signer");
        lv_obj_set_style_text_color(title_label, lv_color_hex(Colors::PRIMARY), 0);
        lv_obj_set_style_text_font(title_label, Fonts::FONT_XLARGE, 0);
        lv_obj_set_width(title_label, lv_pct(100));
        lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);

        // Signed events list container
        lv_obj_t *events_container = lv_obj_create(dashboard);
        lv_obj_set_size(events_container, lv_pct(100), 0);
        lv_obj_set_flex_grow(events_container, 1);
        lv_obj_clear_flag(events_container, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_set_style_bg_color(events_container, lv_color_hex(0x1a1a1a), LV_PART_MAIN);
        lv_obj_set_style_border_width(events_container, 2, LV_PART_MAIN);
        lv_obj_set_style_border_color(events_container, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_radius(events_container, 10, LV_PART_MAIN);
        lv_obj_set_style_pad_all(events_container, 8, LV_PART_MAIN);

        // Create scrollable list for signed events
        signed_events_list = lv_list_create(events_container);
        lv_obj_set_size(signed_events_list, lv_pct(100), lv_pct(100));
        lv_obj_center(signed_events_list);
        lv_obj_set_style_bg_color(signed_events_list, lv_color_hex(0x1a1a1a), LV_PART_MAIN);
        lv_obj_set_style_border_width(signed_events_list, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(signed_events_list, 0, 0);
        lv_obj_set_scroll_dir(signed_events_list, LV_DIR_VER);

        // Initial message when no events are signed yet
        if (signed_events.empty()) {
            lv_obj_t* initial_btn = lv_list_add_btn(signed_events_list, LV_SYMBOL_REFRESH, "Ready to sign Nostr events");
            lv_obj_set_style_text_color(initial_btn, lv_color_hex(0x00FF00), LV_PART_MAIN);
            Layout::wrapListRow(initial_btn);
            lv_obj_t* initial_label = lv_obj_get_child(initial_btn, 1); // Get the label child
            lv_obj_set_style_text_color(initial_label, lv_color_hex(Colors::TEXT), LV_PART_MAIN);
            lv_obj_set_style_text_align(initial_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(initial_btn, lv_color_hex(0x000000), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(initial_btn, LV_OPA_TRANSP, LV_PART_MAIN);
            lv_obj_clear_flag(initial_btn, LV_OBJ_FLAG_CLICKABLE); // Make it non-clickable
        } else {
            // Populate with existing signed events
            for (const auto& event : signed_events) {
                String item_text = event.timestamp + " - " + getReadableEventKind(event.eventKind);
                lv_obj_t* btn = lv_list_add_btn(signed_events_list, LV_SYMBOL_OK, item_text.c_str());
                lv_obj_set_style_bg_color(btn, lv_color_hex(0x2a2a2a), LV_PART_MAIN);
                lv_obj_set_style_text_color(btn, lv_color_hex(Colors::SUCCESS), LV_PART_MAIN);
                lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
                Layout::wrapListRow(btn);
            }
        }

        // Create QR canvas for pairing code display (initially hidden)
        qr_canvas = lv_obj_create(lv_scr_act());
        lv_obj_set_size(qr_canvas, 300, 300);
        lv_obj_align(qr_canvas, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_bg_color(qr_canvas, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_border_width(qr_canvas, 2, LV_PART_MAIN);
        lv_obj_set_style_border_color(qr_canvas, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_add_flag(qr_canvas, LV_OBJ_FLAG_HIDDEN); // Hidden by default
        Display::setQRCanvas(qr_canvas);

        // Action buttons for remote signer
        lv_obj_t* actions = lv_obj_create(dashboard);
        Layout::row(actions, 50);
        const int button_width = lv_pct(48);
        const int button_height = 50;

        // Show Pairing QR Code button
        lv_obj_t *qr_btn = lv_btn_create(actions);
        lv_obj_set_size(qr_btn, button_width, button_height);

        lv_obj_add_event_cb(qr_btn, [](lv_event_t* e) {
            lv_event_code_t code = lv_event_get_code(e);
            if (code == LV_EVENT_CLICKED) {
                Serial.println(RemoteSigner::getBunkerUrl());
                // Reset activity timer
                App::resetActivityTimer();
                // Show PIN verification screen before displaying QR code
                Settings::showPinVerificationScreenForQR();
            }
        }, LV_EVENT_CLICKED, NULL);

        lv_obj_t *qr_label = lv_label_create(qr_btn);
        lv_label_set_text(qr_label, "Pairing QR");
        lv_obj_set_style_text_font(qr_label, Fonts::FONT_DEFAULT, LV_PART_MAIN);
        lv_obj_center(qr_label);

        // Style for QR button (Blue)
        lv_obj_set_style_bg_color(qr_btn, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_text_color(qr_btn, lv_color_hex(Colors::TEXT), LV_PART_MAIN);

        // Settings button
        lv_obj_t *settings_btn = lv_btn_create(actions);
        lv_obj_set_size(settings_btn, button_width, button_height);

        lv_obj_add_event_cb(settings_btn, navigationEventHandler, LV_EVENT_CLICKED, (void*)SCREEN_SETTINGS);

        lv_obj_t *settings_label = lv_label_create(settings_btn);
        lv_label_set_text(settings_label, LV_SYMBOL_SETTINGS " Settings");
        lv_obj_set_style_text_font(settings_label, Fonts::FONT_DEFAULT, LV_PART_MAIN);
        lv_obj_center(settings_label);

        // Style for settings button (Grey)
        lv_obj_set_style_bg_color(settings_btn, lv_color_hex(0x9E9E9E), LV_PART_MAIN);
        lv_obj_set_style_text_color(settings_btn, lv_color_hex(0x000000), LV_PART_MAIN);

        // Set WiFi status label reference for WiFi module
        WiFiManager::setMainStatusLabel(main_wifi_status_label);
    }
    
    static void editClient(const String& key);

    static void cancelClientConfirmation(lv_event_t* event) {
        App::resetActivityTimer();
        lv_obj_t* page = lv_event_get_target(event);
        while (lv_obj_get_parent(page) != lv_scr_act()) page = lv_obj_get_parent(page);
        lv_obj_del(page);
    }

    static void editClient(const String& key) {
        editingClient = key;
        lv_obj_clean(lv_scr_act());
        cleanupGlobalPointers();
        auto view = ClientDetailView::detail(key.c_str(), RemoteSigner::getClientAutomatic(key),
            RemoteSigner::getClientKinds(key).c_str(), RemoteSigner::getClientAutomaticKinds(key).c_str(),
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_CLIENTS); },
            [](lv_event_t*) {
                App::resetActivityTimer();
                String kinds(lv_textarea_get_text(clientKinds));
                String approved(lv_textarea_get_text(clientAutomaticKinds));
                if (!ClientPolicies::parseKinds(kinds.c_str(), 0) ||
                    !ClientPolicies::parseKinds(approved.c_str(), 0)) {
                    showErrorToast("Use comma-separated kinds from 0 to 65535 (up to 32)");
                    return;
                }
                if (!RemoteSigner::setClientPolicy(editingClient,
                    lv_obj_has_state(clientAuto, LV_STATE_CHECKED), kinds, approved)) {
                    showErrorToast("Could not save client permissions");
                    return;
                }
                loadScreen(SCREEN_CLIENTS);
                showSuccessToast("Client permissions saved");
            },
            [](lv_event_t*) {
                App::resetActivityTimer();
                ClientDetailView::confirmation("Reset approvals",
                    "Clear saved per-kind approvals? Other saved permissions stay the same. Unsaved changes will be discarded.",
                    "Reset", cancelClientConfirmation, [](lv_event_t*) {
                        App::resetActivityTimer();
                        if (!RemoteSigner::setClientPolicy(editingClient,
                            RemoteSigner::getClientAutomatic(editingClient),
                            RemoteSigner::getClientKinds(editingClient), "")) {
                            showErrorToast("Could not reset approvals");
                            return;
                        }
                        editClient(editingClient);
                        showSuccessToast("Per-kind approvals reset");
                    });
            },
            [](lv_event_t*) {
                App::resetActivityTimer();
                ClientDetailView::confirmation("Revoke client",
                    "Remove this client's authorization? It will need approval to connect again.",
                    "Revoke", cancelClientConfirmation, [](lv_event_t*) {
                        App::resetActivityTimer();
                        bool saved = RemoteSigner::revokeClient(editingClient);
                        loadScreen(SCREEN_CLIENTS);
                        if (saved) showSuccessToast("Client revoked");
                        else showErrorToast("Revoked for this session; settings save failed");
                    });
            });
        clientAuto = view.automatic;
        clientKinds = view.kinds;
        clientAutomaticKinds = view.automaticKinds;
    }
#ifdef SIGNER_HARDWARE_TEST
    void editClientForTest() {editClient(RemoteSigner::getClientKey(0));}
#endif
    void createClientsScreen() {
        lv_obj_t* title=lv_label_create(lv_scr_act());lv_label_set_text(title,"Authorized Clients");lv_obj_align(title,LV_ALIGN_TOP_MID,0,15);
        lv_obj_t* list=lv_list_create(lv_scr_act());lv_obj_set_size(list,lv_pct(100),lv_disp_get_ver_res(NULL)-125);
        lv_obj_set_width(list,lv_disp_get_hor_res(NULL)-20);lv_obj_align(list,LV_ALIGN_TOP_MID,0,50);
        for(int i=0;i<RemoteSigner::getAuthorizedClientCount();++i) {
            String key=RemoteSigner::getClientKey(i);
            String text=key.substring(0,16)+"...\n"+(RemoteSigner::getClientAutomatic(key)?"Automatic":RemoteSigner::getClientAutomaticKinds(key).isEmpty()?"Ask each time":"Automatic for saved kinds");
            lv_obj_t* button=lv_list_add_btn(list,LV_SYMBOL_EDIT,text.c_str());
            Layout::wrapListRow(button);
            lv_obj_add_event_cb(button,[](lv_event_t* e) {
                App::resetActivityTimer();String key=RemoteSigner::getClientKey((intptr_t)lv_event_get_user_data(e));
                if(!key.isEmpty())editClient(key);
            },LV_EVENT_CLICKED,(void*)(intptr_t)i);
        }
        if(!RemoteSigner::getAuthorizedClientCount())lv_list_add_text(list,"No authorized clients");
        lv_obj_t* back=lv_btn_create(lv_scr_act());lv_obj_set_size(back,290,45);lv_obj_align(back,LV_ALIGN_BOTTOM_MID,0,-15);
        lv_obj_t* text=lv_label_create(back);lv_label_set_text(text,"Back");lv_obj_center(text);
        lv_obj_add_event_cb(back,navigationEventHandler,LV_EVENT_CLICKED,(void*)SCREEN_SETTINGS);
    }

    void createSettingsScreen() {
        String status = WiFiManager::isAPModeActive() ? "AP Mode Active" :
            (WiFiManager::isConnected() ? WiFiManager::getSSID() : "Not Connected");
        String details;
        if (WiFiManager::isAPModeActive()) {
            details = "AP Active\nSSID: " + WiFiManager::getAPSSID() +
                "\nPassword: " + WiFiManager::getAPPassword() + "\nIP: " + WiFiManager::getAPIP();
        }
        auto menu = SettingsView::menu(status.c_str(), details.length() ? details.c_str() : nullptr,
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_SIGNER_STATUS); },
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_SETTINGS_SUB); },
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_WIFI); },
            [](lv_event_t*) { App::resetActivityTimer(); Settings::showPinVerificationScreen(true); },
            [](lv_event_t*) { App::resetActivityTimer(); Settings::showPinVerificationScreen(); },
            [](lv_event_t* event) { WiFiManager::exitAPModeEventHandler(event); },
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_INFO); },
            rebootDeviceEventHandler);
        main_wifi_status_label = menu.wifiStatus;
        WiFiManager::setMainStatusLabel(main_wifi_status_label, true);
    }

    void createWiFiScreen() {
        // Pause background operations for better touch performance
        WiFiManager::pauseBackgroundOperations(true);

        // Create main container
        lv_obj_t* main_container = lv_obj_create(lv_scr_act());
        lv_obj_set_size(main_container, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(main_container, lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_border_width(main_container, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(main_container, 10, LV_PART_MAIN);

        // Title
        lv_obj_t* title = lv_label_create(main_container);
        lv_label_set_text(title, "WiFi Networks");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);
        lv_obj_set_style_text_font(title, Fonts::FONT_LARGE, LV_PART_MAIN);
        lv_obj_set_style_text_color(title, lv_color_hex(Colors::TEXT), 0);

        // WiFi list
        wifi_list = lv_list_create(main_container);
        lv_obj_set_size(wifi_list, lv_pct(100), 0);
        lv_obj_set_flex_grow(wifi_list, 1);
        lv_obj_align(wifi_list, LV_ALIGN_TOP_MID, 0, 50);
        lv_obj_set_style_bg_color(wifi_list, lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_border_color(wifi_list, lv_color_hex(Colors::TEXT), LV_PART_MAIN);
        lv_obj_set_style_border_width(wifi_list, 2, LV_PART_MAIN);
        lv_obj_set_style_pad_all(wifi_list, 10, LV_PART_MAIN);

        // Remove horizontal scroll
        lv_obj_set_scroll_dir(wifi_list, LV_DIR_VER);

        // Style for list items - transparent background with white text
        lv_obj_set_style_bg_color(wifi_list, lv_color_hex(Colors::BACKGROUND), LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(wifi_list, LV_OPA_TRANSP, LV_PART_ITEMS);
        lv_obj_set_style_text_color(wifi_list, lv_color_hex(Colors::TEXT), LV_PART_ITEMS);

        lv_obj_t* scan_text = lv_list_add_text(wifi_list, "Press Scan to find networks");
        lv_obj_set_style_text_color(scan_text, lv_color_hex(Colors::TEXT), LV_PART_MAIN);

        // Scan button - positioned beneath the WiFi list with more spacing
        lv_obj_t* scan_btn = lv_btn_create(main_container);
        lv_obj_set_size(scan_btn, lv_pct(100), 40);
        lv_obj_align(scan_btn, LV_ALIGN_TOP_MID, 0, 390);
        lv_obj_set_style_bg_color(scan_btn, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_add_event_cb(scan_btn, WiFiManager::scanEventHandler, LV_EVENT_CLICKED, NULL);

        lv_obj_t* scan_label = lv_label_create(scan_btn);
        lv_label_set_text(scan_label, "Scan");
        lv_obj_center(scan_label);

        // Back button - old style at top left
        lv_obj_t* back_btn = lv_btn_create(lv_scr_act());
        lv_obj_set_size(back_btn, 40, 40);
        lv_obj_align(back_btn, LV_ALIGN_TOP_LEFT, 10, 10);
        lv_obj_add_event_cb(back_btn, navigationEventHandler, LV_EVENT_CLICKED, (void*)SCREEN_SETTINGS);

        lv_obj_t* back_label = lv_label_create(back_btn);
        lv_label_set_text(back_label, LV_SYMBOL_LEFT);
        lv_obj_center(back_label);

        // Style for Back button (transparent with white border)
        lv_obj_set_style_bg_color(back_btn, lv_color_hex(0x000000), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(back_btn, LV_OPA_0, LV_PART_MAIN);
        lv_obj_set_style_border_color(back_btn, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_border_width(back_btn, 2, LV_PART_MAIN);
        lv_obj_set_style_text_color(back_btn, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_radius(back_btn, 5, LV_PART_MAIN);
        lv_obj_set_style_bg_color(back_btn, lv_color_hex(0x424242), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(back_btn, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_text_color(back_btn, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);

        // Auto-start scan
        WiFiManager::scanEventHandler(NULL);
        Layout::column(main_container, 12);
        lv_obj_clear_flag(main_container, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_top(main_container, 60, 0);

    }
    
    void createWiFiPasswordScreen(const char* ssid) {
        current_screen = SCREEN_WIFI_PASSWORD;

        // Pause background operations for better touch performance
        WiFiManager::pauseBackgroundOperations(true);

        lv_obj_clean(lv_scr_act());
        cleanupGlobalPointers();

        // Store the SSID for WiFi connection
        WiFiManager::setCurrentCredentials(ssid, "");

        // Create main container
        lv_obj_t* main_container = lv_obj_create(lv_scr_act());
        lv_obj_set_size(main_container, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(main_container, lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_border_width(main_container, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(main_container, 10, LV_PART_MAIN);

        // Title
        lv_obj_t* title = lv_label_create(main_container);
        lv_label_set_text_fmt(title, "Connect to: %s", ssid);
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 15);
        lv_obj_set_style_text_font(title, Fonts::FONT_LARGE, LV_PART_MAIN);
        lv_obj_set_style_text_color(title, lv_color_hex(Colors::TEXT), 0);

        // Password input
        lv_obj_t* password_textarea = lv_textarea_create(main_container);
        lv_obj_set_size(password_textarea, lv_pct(100), 50);
        lv_obj_align(password_textarea, LV_ALIGN_TOP_MID, 0, 60);
        lv_textarea_set_placeholder_text(password_textarea, "Enter WiFi password");
        lv_textarea_set_password_mode(password_textarea, false);
        lv_textarea_set_one_line(password_textarea, true);

        // Style the password input field
        lv_obj_set_style_bg_color(password_textarea, lv_color_hex(0x2c2c2c), LV_PART_MAIN);
        lv_obj_set_style_border_color(password_textarea, lv_color_hex(Colors::TEXT), LV_PART_MAIN);
        lv_obj_set_style_border_width(password_textarea, 2, LV_PART_MAIN);
        lv_obj_set_style_text_color(password_textarea, lv_color_hex(Colors::TEXT), LV_PART_MAIN);
        lv_obj_set_style_text_color(password_textarea, lv_color_hex(0x9E9E9E), LV_PART_TEXTAREA_PLACEHOLDER);
        lv_obj_set_style_pad_all(password_textarea, 10, LV_PART_MAIN);

        // Status label (hidden initially)
        lv_obj_t* status_label = lv_label_create(main_container);
        lv_obj_set_style_text_color(status_label, lv_color_hex(0xFFFFFF), 0);
        lv_obj_align(status_label, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_flag(status_label, LV_OBJ_FLAG_HIDDEN);
        WiFiManager::setStatusLabel(status_label);

        // Keyboard - full screen width
        lv_obj_t* kb = lv_keyboard_create(lv_scr_act());
        lv_keyboard_set_textarea(kb, password_textarea);
        lv_obj_add_event_cb(kb, WiFiManager::passwordKBEventHandler, LV_EVENT_ALL, NULL);

        // Back button - old style at top left
        lv_obj_t* back_btn = lv_btn_create(lv_scr_act());
        lv_obj_set_size(back_btn, 40, 40);
        lv_obj_align(back_btn, LV_ALIGN_TOP_LEFT, 10, 10);
        lv_obj_add_event_cb(back_btn, WiFiManager::passwordBackEventHandler, LV_EVENT_CLICKED, NULL);

        lv_obj_t* back_label = lv_label_create(back_btn);
        lv_label_set_text(back_label, LV_SYMBOL_LEFT);
        lv_obj_center(back_label);

        // Style for Back button (transparent with white border)
        lv_obj_set_style_bg_color(back_btn, lv_color_hex(0x000000), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(back_btn, LV_OPA_0, LV_PART_MAIN);
        lv_obj_set_style_border_color(back_btn, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_border_width(back_btn, 2, LV_PART_MAIN);
        lv_obj_set_style_text_color(back_btn, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_radius(back_btn, 5, LV_PART_MAIN);
        lv_obj_set_style_bg_color(back_btn, lv_color_hex(0x424242), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(back_btn, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_text_color(back_btn, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
        Layout::column(main_container, 12);
        Layout::bindKeyboard(kb, main_container);
        lv_obj_set_style_pad_top(main_container, 60, 0);

    }
    
    void createSettingsSubScreen() {
        auto view = SettingsView::device(Settings::getWakeScreenOnSigning(), Display::getRotation(),
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_SETTINGS); },
            [](lv_event_t* event) {
                App::resetActivityTimer();
                if (!SettingsActions::saveWakeSwitch(lv_event_get_target(event)))
                    showErrorToast("Could not save setting");
            },
            [](lv_event_t*) {
                App::resetActivityTimer();
                Display::setRotation(Display::getRotation() + 1);
                lv_label_set_text_fmt(rotation_value_label, "%u° " LV_SYMBOL_REFRESH,
                    unsigned(Display::getRotation()) * 90);
                lv_obj_update_layout(lv_scr_act());
            },
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_AP_PASSWORD); },
            [](lv_event_t*) { App::resetActivityTimer(); Settings::showPinManagementScreen(); });
        rotation_value_label = view.angle;
    }

    void createAPPasswordScreen() {
        auto editor = SettingsView::editor(Settings::getAPPassword().c_str(),
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_SETTINGS_SUB); },
            [](lv_event_t*) {
                App::resetActivityTimer();
                auto result = SettingsActions::savePasswordDraft(ap_password_textarea);
                if (result == SettingsActions::PasswordSave::Invalid) {
                    showErrorToast("Use 8-63 characters");
                    return;
                }
                if (result == SettingsActions::PasswordSave::Failed) {
                    showErrorToast("Could not save password");
                    return;
                }
                loadScreen(SCREEN_SETTINGS_SUB);
                showSuccessToast("Password saved");
            });
        ap_password_textarea = editor.field;
    }

    void createInfoScreen() {
        String heap = String(ESP.getFreeHeap()) + " bytes";
        String wifi = WiFiManager::isAPModeActive() ? "AP Mode Active" :
            (WiFiManager::isConnected() ? WiFiManager::getSSID() : "Not connected");
        String ip = WiFiManager::isAPModeActive() ? WiFiManager::getAPIP() :
            (WiFiManager::isConnected() ? WiFiManager::getLocalIP() : "Not connected");
        DeviceInfoView::page(RemoteSigner::getRelayUrl().c_str(), RemoteSigner::getPublicKey().c_str(),
            App::getVersion().c_str(), heap.c_str(), WiFi.macAddress().c_str(), wifi.c_str(), ip.c_str(),
            [](lv_event_t*) { App::resetActivityTimer(); loadScreen(SCREEN_SETTINGS); });
    }

    void showMessage(String title, String message) {
        // Create message overlay
        lv_obj_t* msg_overlay = lv_obj_create(lv_scr_act());
        lv_obj_set_size(msg_overlay, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(msg_overlay, lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(msg_overlay, LV_OPA_80, LV_PART_MAIN);
        lv_obj_set_style_border_width(msg_overlay, 0, LV_PART_MAIN);

        // Message box
        lv_obj_t* msg_box = lv_obj_create(msg_overlay);
        lv_obj_set_size(msg_box, lv_pct(95), lv_pct(95));
        Layout::column(msg_box, 10);
        lv_obj_clear_flag(msg_box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_center(msg_box);
        lv_obj_set_style_bg_color(msg_box, lv_color_hex(0x2c2c2c), LV_PART_MAIN);
        lv_obj_set_style_border_color(msg_box, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_border_width(msg_box, 2, LV_PART_MAIN);
        lv_obj_set_style_radius(msg_box, 10, LV_PART_MAIN);

        // Title
        lv_obj_t* title_label = lv_label_create(msg_box);
        lv_label_set_text(title_label, title.c_str());
        lv_obj_set_width(title_label, lv_pct(100));
        lv_label_set_long_mode(title_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(title_label, LV_ALIGN_TOP_MID, 0, 20);
        lv_obj_set_style_text_font(title_label, Fonts::FONT_DEFAULT, LV_PART_MAIN);
        lv_obj_set_style_text_color(title_label, lv_color_hex(Colors::TEXT), 0);

        // Message
        lv_obj_t* body = lv_obj_create(msg_box);
        Layout::column(body, 4);
        lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(body, 0, 0);
        lv_obj_set_size(body, lv_pct(100), 0);
        lv_obj_set_flex_grow(body, 1);
        lv_obj_t* msg_label = lv_label_create(body);
        lv_label_set_text(msg_label, message.c_str());
        lv_obj_align(msg_label, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_text_color(msg_label, lv_color_hex(Colors::TEXT), 0);
        lv_label_set_long_mode(msg_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(msg_label, lv_pct(100));

        // OK button
        lv_obj_t* ok_btn = lv_btn_create(msg_box);
        lv_obj_set_size(ok_btn, 80, 35);
        lv_obj_align(ok_btn, LV_ALIGN_BOTTOM_MID, 0, -15);
        lv_obj_set_style_bg_color(ok_btn, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_add_event_cb(ok_btn, [](lv_event_t *e) {
            // Reset activity timer on OK button click
            App::resetActivityTimer();
            lv_obj_t* overlay = (lv_obj_t*)lv_event_get_user_data(e);
            lv_obj_del(overlay);
        }, LV_EVENT_CLICKED, msg_overlay);

        lv_obj_t* ok_label = lv_label_create(ok_btn);
        lv_label_set_text(ok_label, "OK");
        lv_obj_center(ok_label);

        Serial.println(title + ": " + message);
    }

    static lv_obj_t* confirmationOverlay=nullptr;
#ifdef SIGNER_HARDWARE_TEST
    void respondExtraForTest() {
        if(confirmationOverlay && lv_obj_is_valid(confirmationOverlay)) {
            auto* button=lv_obj_get_child(lv_obj_get_child(confirmationOverlay,0),4);
            if(button)lv_event_send(button,LV_EVENT_CLICKED,nullptr);
        }
    }
    void keypadScreenForTest() {
        lv_obj_clean(lv_scr_act());cleanupGlobalPointers();
        auto* title=lv_label_create(lv_scr_act());lv_label_set_text(title,"Touch test: not your PIN");lv_obj_align(title,LV_ALIGN_TOP_MID,0,15);
        auto* count=lv_label_create(lv_scr_act());lv_label_set_text(count,"Digits entered: 0");lv_obj_align(count,LV_ALIGN_TOP_MID,0,50);
        auto* text=lv_textarea_create(lv_scr_act());lv_obj_set_size(text,280,50);lv_obj_align(text,LV_ALIGN_TOP_MID,0,85);
        lv_textarea_set_one_line(text,true);lv_textarea_set_password_mode(text,true);lv_textarea_set_password_show_time(text,0);
        lv_textarea_set_accepted_chars(text,"0123456789");
        lv_obj_add_event_cb(text,[](lv_event_t* e) {
            size_t length=strlen(lv_textarea_get_text(lv_event_get_target(e)));
            lv_label_set_text_fmt((lv_obj_t*)lv_event_get_user_data(e),"Digits entered: %u",unsigned(length));
            Serial.printf("TEST,keypad_count,%u\n",unsigned(length));
        },LV_EVENT_VALUE_CHANGED,count);
        auto* keyboard=lv_keyboard_create(lv_scr_act());PinKeypad::configure(keyboard);lv_keyboard_set_textarea(keyboard,text);
    }
    void respondConfirmationForTest(bool approved) {
        if(confirmationOverlay && lv_obj_is_valid(confirmationOverlay)) {
            auto* box=lv_obj_get_child(confirmationOverlay,0);
            auto* button=lv_obj_get_child(box,approved?2:3);
            lv_event_send(button,LV_EVENT_CLICKED,nullptr);
        }
    }
#endif
    void dismissConfirmationDialog() {
        if(confirmationOverlay && lv_obj_is_valid(confirmationOverlay))lv_obj_del(confirmationOverlay);
        confirmationOverlay=nullptr;
    }
    struct ConfirmationCallbacks {
        std::function<void(bool)> once;
        std::function<void()> extra;
    };
    void showConfirmationDialog(String title, String message, std::function<void(bool)> callback,
                                const String& extraLabel, std::function<void()> extraCallback,
                                const String& approveLabel) {
        const bool hasExtra=bool(extraCallback);
        dismissConfirmationDialog();
        // Create message overlay
        lv_obj_t* msg_overlay = lv_obj_create(lv_scr_act());
        lv_obj_set_size(msg_overlay, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(msg_overlay, lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(msg_overlay, LV_OPA_80, LV_PART_MAIN);
        lv_obj_set_style_border_width(msg_overlay, 0, LV_PART_MAIN);

        // Message box
        lv_obj_t* msg_box = lv_obj_create(msg_overlay);
        lv_obj_set_size(msg_box, lv_pct(95), lv_pct(95));
        Layout::column(msg_box, 10);
        lv_obj_clear_flag(msg_box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_center(msg_box);
        lv_obj_set_style_bg_color(msg_box, lv_color_hex(0x2c2c2c), LV_PART_MAIN);
        lv_obj_set_style_border_color(msg_box, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_border_width(msg_box, 2, LV_PART_MAIN);
        lv_obj_set_style_radius(msg_box, 10, LV_PART_MAIN);

        // Title
        lv_obj_t* title_label = lv_label_create(msg_box);
        lv_label_set_text(title_label, title.c_str());
        lv_obj_set_width(title_label, lv_pct(100));
        lv_label_set_long_mode(title_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(title_label, LV_ALIGN_TOP_MID, 0, 20);
        lv_obj_set_style_text_font(title_label, Fonts::FONT_DEFAULT, LV_PART_MAIN);
        lv_obj_set_style_text_color(title_label, lv_color_hex(Colors::TEXT), 0);

        lv_obj_t* message_parent = lv_obj_create(msg_box);
        Layout::column(message_parent, 4);
        lv_obj_set_style_bg_opa(message_parent, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(message_parent, 0, 0);
        lv_obj_set_size(message_parent, lv_pct(100), 0);
        lv_obj_set_flex_grow(message_parent, 1);
        lv_obj_t* msg_label = lv_label_create(message_parent);
        lv_label_set_text(msg_label, message.c_str());
        lv_obj_set_style_text_color(msg_label, lv_color_hex(Colors::TEXT), 0);
        lv_label_set_long_mode(msg_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(msg_label, lv_pct(100));
        // Store callback in user data
        auto* callbackPtr = new ConfirmationCallbacks{callback,extraCallback};

        // Approve button
        lv_obj_t* approve_btn = lv_btn_create(msg_box);
        lv_obj_set_size(approve_btn,lv_pct(100),40);
        if(hasExtra)lv_obj_align(approve_btn,LV_ALIGN_BOTTOM_MID,0,-105);
        else lv_obj_align(approve_btn,LV_ALIGN_BOTTOM_LEFT,20,-15);
        lv_obj_set_style_bg_color(approve_btn, lv_color_hex(Colors::SUCCESS), LV_PART_MAIN);
        lv_obj_add_event_cb(approve_btn, [](lv_event_t *e) {
            App::resetActivityTimer();
            lv_obj_t* overlay = (lv_obj_t*)lv_event_get_user_data(e);
            auto* callbackPtr = (ConfirmationCallbacks*)lv_obj_get_user_data(overlay);
            if (callbackPtr) {
                auto callback=callbackPtr->once;
                lv_obj_del(overlay);
                callback(true);
            }
        }, LV_EVENT_CLICKED, msg_overlay);

        lv_obj_t* approve_label = lv_label_create(approve_btn);
        lv_label_set_text(approve_label,approveLabel.c_str());
        lv_obj_center(approve_label);

        // Deny button
        lv_obj_t* deny_btn = lv_btn_create(msg_box);
        lv_obj_set_size(deny_btn,lv_pct(100),40);
        if(hasExtra)lv_obj_align(deny_btn,LV_ALIGN_BOTTOM_MID,0,-15);
        else lv_obj_align(deny_btn,LV_ALIGN_BOTTOM_RIGHT,-20,-15);
        lv_obj_set_style_bg_color(deny_btn, lv_color_hex(Colors::ERROR), LV_PART_MAIN);
        lv_obj_add_event_cb(deny_btn, [](lv_event_t *e) {
            App::resetActivityTimer();
            lv_obj_t* overlay = (lv_obj_t*)lv_event_get_user_data(e);
            auto* callbackPtr = (ConfirmationCallbacks*)lv_obj_get_user_data(overlay);
            if (callbackPtr) {
                auto callback=callbackPtr->once;
                lv_obj_del(overlay);
                callback(false);
            }
        }, LV_EVENT_CLICKED, msg_overlay);

        lv_obj_t* deny_label = lv_label_create(deny_btn);
        lv_label_set_text(deny_label,hasExtra?"Reject":"Deny");
        lv_obj_center(deny_label);

        if(hasExtra) {
            auto* button=lv_btn_create(msg_box);lv_obj_set_size(button,lv_pct(100),40);
            lv_obj_align(button,LV_ALIGN_BOTTOM_MID,0,-60);
            lv_obj_add_event_cb(button,[](lv_event_t* e) {
                App::resetActivityTimer();auto* overlay=(lv_obj_t*)lv_event_get_user_data(e);
                auto callback=((ConfirmationCallbacks*)lv_obj_get_user_data(overlay))->extra;
                lv_obj_del(overlay);callback();
            },LV_EVENT_CLICKED,msg_overlay);
            auto* label=lv_label_create(button);lv_label_set_text(label,extraLabel.c_str());lv_obj_center(label);
        }
        // Store callback pointer in overlay user data
        lv_obj_set_user_data(msg_overlay, callbackPtr);
        confirmationOverlay=msg_overlay;
        lv_obj_add_event_cb(msg_overlay,[](lv_event_t* e) {
            auto* overlay=lv_event_get_target(e);
            delete (ConfirmationCallbacks*)lv_obj_get_user_data(overlay);
            if(confirmationOverlay==overlay)confirmationOverlay=nullptr;
        },LV_EVENT_DELETE,nullptr);

        Serial.println("Confirmation dialog shown: " + title);
    }
    
    void navigationEventHandler(lv_event_t* e) {
        lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_CLICKED) {
            // Reset activity timer on navigation
            App::resetActivityTimer();
            
            // Resume background operations when leaving WiFi screens
            if (current_screen == SCREEN_WIFI || current_screen == SCREEN_WIFI_PASSWORD) {
                WiFiManager::pauseBackgroundOperations(false);
            }
            
            screen_state_t target_screen = (screen_state_t)(uintptr_t)lv_event_get_user_data(e);
            loadScreen(target_screen);
        }
    }
    
    void rebootDeviceEventHandler(lv_event_t* e) {
        lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_CLICKED) {
            // Reset activity timer on reboot button click
            App::resetActivityTimer();
            
            // Show confirmation dialog
            showMessage("Reboot Device", "Are you sure you want to reboot the device? This will restart all services.");
            
            // Create a timer to reboot after showing the message
            lv_timer_create([](lv_timer_t* timer) {
                Serial.println("Rebooting device...");
                showMessage("Rebooting...", "Please wait while the device reboots...");
                
                // Clean up any resources before reboot
                Display::turnOffBacklight();
                Display::cleanup();
                UI::cleanup();
                
                // Small delay to ensure cleanup is complete
                delay(500);
                
                // Reboot the ESP32
                ESP.restart();
                
                lv_timer_del(timer);
            }, 3000, NULL); // 3 second delay to show the message
        }
    }

    // Getters and setters
    lv_obj_t* getWiFiList() { return wifi_list; }
    lv_obj_t* getInvoiceLabel() { return invoice_label; }
    lv_obj_t* getInvoiceSpinner() { return invoice_spinner; }
    
    void setQRCanvas(lv_obj_t* canvas) { qr_canvas = canvas; }
    
    screen_state_t getCurrentScreen() { return current_screen; }
    
    void showPairingQRCode() {
        // Get bunker URL from RemoteSigner
        String bunkerUrl = RemoteSigner::getBunkerUrl();

        if (bunkerUrl.length() == 0) {
            showMessage("Error", "No bunker URL available. Check configuration.");
            return;
        }

        // Create pairing QR screen overlay
        lv_obj_t* pairing_overlay = lv_obj_create(lv_scr_act());
        lv_obj_set_size(pairing_overlay, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(pairing_overlay, lv_color_hex(Colors::BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(pairing_overlay, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(pairing_overlay, 0, LV_PART_MAIN);

        const bool landscape = lv_disp_get_hor_res(NULL) > lv_disp_get_ver_res(NULL);
        lv_obj_set_style_pad_all(pairing_overlay, 10, 0);
        lv_obj_clear_flag(pairing_overlay, LV_OBJ_FLAG_SCROLLABLE);
        // Title
        lv_obj_t* title = lv_label_create(pairing_overlay);
        lv_label_set_text(title, "Pairing QR Code");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);
        lv_obj_set_style_text_font(title, Fonts::FONT_XLARGE, LV_PART_MAIN);
        lv_obj_set_style_text_color(title, lv_color_hex(Colors::PRIMARY), 0);

        // Instruction text
        lv_obj_t* instruction = lv_label_create(pairing_overlay);
        lv_label_set_text(instruction, "Scan this QR code with your Nostr client\nto pair with this remote signer");
        lv_obj_align(instruction, LV_ALIGN_TOP_MID, 0, 60);
        lv_obj_set_style_text_color(instruction, lv_color_hex(Colors::TEXT), 0);
        lv_obj_set_style_text_align(instruction, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(instruction, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(instruction, landscape ? 145 : 280);
        if (landscape) {
            lv_obj_set_style_text_font(title, Fonts::FONT_DEFAULT, 0);
            lv_obj_set_width(title, 145);
            lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 15);
            lv_obj_align(instruction, LV_ALIGN_TOP_LEFT, 0, 60);
        }

        // QR Code canvas
        lv_obj_t* pairing_qr_canvas = lv_canvas_create(pairing_overlay);
        lv_obj_set_size(pairing_qr_canvas, 284, 284);
        lv_obj_set_style_pad_all(pairing_qr_canvas, 0, 0);
        lv_obj_align(pairing_qr_canvas, landscape ? LV_ALIGN_RIGHT_MID : LV_ALIGN_CENTER, 0, landscape ? 0 : 20);
        lv_obj_set_style_bg_color(pairing_qr_canvas, lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_border_width(pairing_qr_canvas, 2, LV_PART_MAIN);
        lv_obj_set_style_border_color(pairing_qr_canvas, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);

        // Set the QR canvas for display and show the QR code
        Display::setQRCanvas(pairing_qr_canvas);
        Display::displayQRCode(bunkerUrl);

        // Back button
        lv_obj_t* back_btn = lv_btn_create(pairing_overlay);
        lv_obj_set_size(back_btn, 120, 40);
        lv_obj_align(back_btn, landscape ? LV_ALIGN_BOTTOM_LEFT : LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_event_cb(back_btn, [](lv_event_t* e) {
            lv_event_code_t code = lv_event_get_code(e);
            if (code == LV_EVENT_CLICKED) {
                // Reset activity timer
                App::resetActivityTimer();
                
                // Clean up any remaining PIN verification keyboards
                Settings::cleanupPinVerificationQRKeyboard();
                
                // Close the pairing overlay and return to home screen
                lv_obj_t* overlay = lv_obj_get_parent(lv_event_get_target(e));
                lv_obj_del(overlay);
                // Restore original QR canvas reference
                qr_canvas = lv_obj_create(lv_scr_act());
                lv_obj_set_size(qr_canvas, 300, 300);
                lv_obj_align(qr_canvas, LV_ALIGN_CENTER, 0, 0);
                lv_obj_set_style_bg_color(qr_canvas, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
                lv_obj_set_style_border_width(qr_canvas, 2, LV_PART_MAIN);
                lv_obj_set_style_border_color(qr_canvas, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
                lv_obj_add_flag(qr_canvas, LV_OBJ_FLAG_HIDDEN);
                Display::setQRCanvas(qr_canvas);
            }
        }, LV_EVENT_CLICKED, NULL);

        lv_obj_t* back_label = lv_label_create(back_btn);
        lv_label_set_text(back_label, LV_SYMBOL_LEFT " Back");
        lv_obj_set_style_text_font(back_label, Fonts::FONT_DEFAULT, LV_PART_MAIN);
        lv_obj_center(back_label);

        // Style for Back button
        lv_obj_set_style_bg_color(back_btn, lv_color_hex(0x9E9E9E), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(back_btn, LV_OPA_TRANSP, LV_PART_MAIN);
        // border and text color blue
        lv_obj_set_style_border_color(back_btn, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_border_width(back_btn, 2, LV_PART_MAIN);
        lv_obj_set_style_text_color(back_btn, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_radius(back_btn, 5, LV_PART_MAIN);
    }
    
    void addSignedEvent(const String& eventKind, const String& content, const String& timestamp) {
        bool wasEmpty = signed_events.empty();
        if (signed_events.size() == MAX_SIGNED_EVENTS) signed_events.pop_back();
        signed_events.insert(signed_events.begin(), SignedEvent{eventKind, timestamp});
        if (signed_events_list && lv_obj_is_valid(signed_events_list)) {
            if (wasEmpty) lv_obj_clean(signed_events_list);
            if (lv_obj_get_child_cnt(signed_events_list) == MAX_SIGNED_EVENTS)
                lv_obj_del(lv_obj_get_child(signed_events_list, -1));
            String text = timestamp + " - " + getReadableEventKind(eventKind);
            lv_obj_t* row = lv_list_add_btn(signed_events_list, LV_SYMBOL_OK, text.c_str());
            lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
            lv_obj_set_style_text_color(row, lv_color_hex(Colors::SUCCESS), LV_PART_MAIN);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
            Layout::wrapListRow(row);
            lv_obj_move_to_index(row, 0);
        }

        Serial.println("Added signed event to list: Kind " + eventKind + " at " + timestamp);
    }
    
    void showEventSignedNotification(const String& eventKind, const String& content) {
        // Create timestamp using NTP synchronized time
        unsigned long epochTime = RemoteSigner::getUnixTimestamp();
        if (epochTime == 0) {
            // Fallback to system time if NTP not available
            time_t now;
            time(&now);
            epochTime = now;
        }

        // Add GMT+1 offset (3600 seconds)
        epochTime += 3600;

        time_t adjustedTime = epochTime;
        struct tm * timeinfo = gmtime(&adjustedTime);

        char timeStr[64];
        strftime(timeStr, sizeof(timeStr), "%H:%M:%S", timeinfo);

        // Add event to the persistent list instead of temporary notification
        addSignedEvent(eventKind, content, String(timeStr));

        Serial.println("Event signed and added to persistent list: Kind " + eventKind);
    }
    
    void showSigningModal() {
        // Don't create if already exists
        if (signing_modal != NULL) {
            return;
        }

        // Create modal overlay
        signing_modal = lv_obj_create(lv_scr_act());
        lv_obj_set_size(signing_modal, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(signing_modal, lv_color_hex(0x000000), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(signing_modal, LV_OPA_80, LV_PART_MAIN);
        lv_obj_set_style_border_width(signing_modal, 0, LV_PART_MAIN);

        // Create modal content box
        lv_obj_t* modal_box = lv_obj_create(signing_modal);
        lv_obj_set_size(modal_box, 250, 120);
        lv_obj_center(modal_box);
        lv_obj_set_style_bg_color(modal_box, lv_color_hex(0x2c2c2c), LV_PART_MAIN);
        lv_obj_set_style_border_color(modal_box, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_border_width(modal_box, 2, LV_PART_MAIN);
        lv_obj_set_style_radius(modal_box, 10, LV_PART_MAIN);
        lv_obj_set_style_pad_all(modal_box, 20, LV_PART_MAIN);

        // Create spinner
        signing_modal_spinner = lv_spinner_create(modal_box, 1000, 60);
        lv_obj_set_size(signing_modal_spinner, 40, 40);
        lv_obj_align(signing_modal_spinner, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_style_arc_color(signing_modal_spinner, lv_color_hex(Colors::PRIMARY), LV_PART_MAIN);

        // Create status label
        signing_modal_label = lv_label_create(modal_box);
        lv_label_set_text(signing_modal_label, "Signing event");
        lv_obj_align(signing_modal_label, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_text_font(signing_modal_label, Fonts::FONT_DEFAULT, LV_PART_MAIN);
        lv_obj_set_style_text_color(signing_modal_label, lv_color_hex(Colors::TEXT), LV_PART_MAIN);
        lv_obj_set_style_text_align(signing_modal_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

        Serial.println("UI::showSigningModal() - Signing modal displayed");
    }
    
    void updateSigningModalText(const String& text) {
        if (signing_modal_label != NULL && lv_obj_is_valid(signing_modal_label)) {
            lv_label_set_text(signing_modal_label, text.c_str());
            Serial.println("UI::updateSigningModalText() - Updated to: " + text);
        }
    }
    
    void hideSigningModal() {
        if (signing_modal != NULL && lv_obj_is_valid(signing_modal)) {
            lv_obj_del(signing_modal);
            signing_modal = NULL;
            signing_modal_label = NULL;
            signing_modal_spinner = NULL;
            Serial.println("UI::hideSigningModal() - Signing modal hidden");
        }
    }
    
    void hideSigningModalDelayed(uint32_t delayMs) {
        if (signing_modal != NULL && lv_obj_is_valid(signing_modal)) {
            // Create a timer to hide the modal after delay
            lv_timer_create([](lv_timer_t* timer) {
                hideSigningModal();
                lv_timer_del(timer);
            }, delayMs, NULL);
            Serial.println("UI::hideSigningModalDelayed() - Scheduled modal hide in " + String(delayMs) + "ms");
        }
    }
    
    // Toast notification implementation
    static void toastTimerCallback(lv_timer_t* timer) {
        hideToast();
    }
    
    void showToast(const String& message, uint32_t color, uint32_t durationMs) {
        hideToast();

        toast_container = lv_obj_create(lv_scr_act());
        lv_obj_set_size(toast_container, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_align(toast_container, LV_ALIGN_BOTTOM_MID, 0, -80);
        lv_obj_set_style_bg_color(toast_container, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(toast_container, 220, 0); // Semi-transparent
        lv_obj_set_style_radius(toast_container, 8, 0);
        lv_obj_set_style_pad_all(toast_container, 12, 0);
        lv_obj_set_style_border_width(toast_container, 0, 0);

        toast_label = lv_label_create(toast_container);
        lv_label_set_text(toast_label, message.c_str());
        lv_obj_set_style_text_color(toast_label, lv_color_hex(Colors::TEXT), 0);
        lv_obj_set_style_text_font(toast_label, Fonts::FONT_DEFAULT, 0);
        lv_obj_center(toast_label);

        lv_obj_set_size(toast_container, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

        toast_timer = lv_timer_create(toastTimerCallback, durationMs, NULL);
        lv_timer_set_repeat_count(toast_timer, 1);

        Serial.println("UI::showToast() - " + message);
    }
    
    void showErrorToast(const String& message) {
        showToast(message, Colors::ERROR, 2000);
    }
    
    void showWarningToast(const String& message) {
        showToast(message, Colors::WARNING, 2000);
    }
    
    void showSuccessToast(const String& message) {
        showToast(message, Colors::SUCCESS, 2000);
    }
    
    void hideToast() {
        if (toast_container != NULL && lv_obj_is_valid(toast_container)) {
            lv_obj_del(toast_container);
            toast_container = NULL;
            toast_label = NULL;
        }

        if (toast_timer != NULL) {
            lv_timer_del(toast_timer);
            toast_timer = NULL;
        }
    }
}
