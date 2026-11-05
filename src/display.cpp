#include "display.h"
#include "app.h"
#include "settings.h"
#include <Arduino.h>
#include <Preferences.h>

// Forward declarations for external UI elements from ui.cpp
namespace UI {
    extern lv_obj_t* getInvoiceLabel();
    extern lv_obj_t* getInvoiceSpinner();
}

namespace Display {
    // Global display instances
    Arduino_DataBus *bus = nullptr;
    Arduino_GFX *g = nullptr;
    Arduino_Canvas *gfx = nullptr;
    AXS15231B_Touch touch(Touch_SCL, Touch_SDA, Touch_INT, Touch_ADDR, TFT_rot);
    
    // Display configuration
    static const uint16_t screenWidth = TFT_WIDTH;
    static const uint16_t screenHeight = TFT_HEIGHT;
    static lv_disp_draw_buf_t draw_buf;
    static lv_color_t *buf1 = nullptr;
    static lv_disp_t *display = nullptr;
    static uint8_t current_rotation = TFT_rot;
    
    // Touch coordinates
    static int32_t last_x = 0, last_y = 0;
    
    // Display objects
    static lv_obj_t* qr_canvas = nullptr;
    
    // Backlight timeout management
    static unsigned long last_activity_time = 0;
    static bool backlight_on = true;
    static const unsigned long BACKLIGHT_TIMEOUT = 30000; // 30 seconds
    // EVENT_SIGNING_BACKLIGHT_TIMEOUT to turn on backlight during signing
    static const unsigned long EVENT_SIGNING_BACKLIGHT_TIMEOUT = 5000; // 5 seconds

    void init() {
        Serial.println("=== Initializing ArduinoGFX display ===");
        Preferences preferences;
        if (preferences.begin("display", true)) {
            current_rotation = preferences.getUChar("rotation", TFT_rot) % 4;
            preferences.end();
        }
        
        try {
            // Initialize ArduinoGFX display
            Serial.println("Creating bus...");
            bus = new Arduino_ESP32QSPI(TFT_CS, TFT_SCK, TFT_SDA0, TFT_SDA1, TFT_SDA2, TFT_SDA3);
            Serial.println("Creating display...");
            g = new Arduino_AXS15231B(bus, GFX_NOT_DEFINED, 0, false, TFT_res_W, TFT_res_H);
            Serial.println("Creating canvas...");
            gfx = new Arduino_Canvas(TFT_res_W, TFT_res_H, g, 0, 0, current_rotation);
            touch.setRotation(current_rotation);
            
            Serial.println("Starting display...");
            if (!gfx->begin(40000000UL)) {
                Serial.println("ERROR: Failed to initialize display!");
                return;
            }
            Serial.println("Display initialized successfully");
            
            // Initialize backlight pin and turn on backlight
            pinMode(TFT_BL, OUTPUT);
            turnOnBacklight();
            initBacklightTimeout();
            
            // Clear display
            Serial.println("Clearing display...");
            gfx->fillScreen(BLACK);
            gfx->flush();
            Serial.println("Display cleared");
            
            // Basic touch initialization only
            Serial.println("=== TOUCH INITIALIZATION ===");
            
            // Initialize touch controller
            Serial.println("Initializing touch controller...");
            Serial.printf("Touch pins - SDA:%d, SCL:%d, INT:%d, ADDR:0x%02X\n", Touch_SDA, Touch_SCL, Touch_INT, Touch_ADDR);
            
            if (!touch.begin()) {
                Serial.println("ERROR: Failed to initialize touch controller!");
                // Continue anyway for debugging
            } else {
                Serial.println("Touch controller initialized successfully");
                
                // Configure touch calibration
                touch.enOffsetCorrection(true);
                touch.setOffsets(Touch_X_min, Touch_X_max, TFT_res_W-1, Touch_Y_min, Touch_Y_max, TFT_res_H-1);
                Serial.println("Touch calibration configured");
            }
            
            // Initialize LVGL
            Serial.println("Initializing LVGL...");
            lv_init();
            Serial.println("LVGL initialized, setting up display driver...");
            setupLVGL();
            
            Serial.println("=== ArduinoGFX display initialization complete ===");
        } catch (...) {
            Serial.println("EXCEPTION during display initialization!");
        }
    }
    
    void cleanup() {
        // Clean up LVGL objects
        if (qr_canvas && lv_obj_is_valid(qr_canvas)) {
            lv_obj_del(qr_canvas);
            qr_canvas = nullptr;
        }
        
        // Clean up display buffer
        if (buf1 != nullptr) {
            heap_caps_free(buf1);
            buf1 = nullptr;
        }
        
        // Touch cleanup handled automatically (stack object)
        if (gfx != nullptr) {
            delete gfx;
            gfx = nullptr;
        }
        if (g != nullptr) {
            delete g;
            g = nullptr;
        }
        if (bus != nullptr) {
            delete bus;
            bus = nullptr;
        }
        
        Serial.println("Display module cleaned up");
    }
    
    void setRotation(int rotation) {
        if (!gfx || !display) return;
        current_rotation = ((rotation % 4) + 4) % 4;
        gfx->setRotation(current_rotation);
        touch.setRotation(current_rotation);
        display->driver->hor_res = gfx->width();
        display->driver->ver_res = gfx->height();
        lv_disp_drv_update(display, display->driver);
        lv_obj_invalidate(lv_scr_act());
        Preferences preferences;
        if (preferences.begin("display", false)) {
            preferences.putUChar("rotation", current_rotation);
            preferences.end();
        }
    }

    int getRotation() {
        return current_rotation;
    }
    
    void setupLVGL() {
        // Flush completes synchronously into the canvas; a second LVGL buffer
        // cannot overlap rendering with transfers and would waste internal RAM.
        uint32_t bufSize = screenWidth * screenHeight / 5;
        buf1 = (lv_color_t*)heap_caps_malloc(bufSize * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        
        if (!buf1) {
            Serial.println("ERROR: Failed to allocate LVGL display buffer!");
            return;
        }
        
        // Setup buffer to use for display
        lv_disp_draw_buf_init(&draw_buf, buf1, nullptr, bufSize);

        // Setup & Initialize the display device driver
        static lv_disp_drv_t disp_drv;
        lv_disp_drv_init(&disp_drv);
        disp_drv.hor_res = gfx->width();
        disp_drv.ver_res = gfx->height();
        disp_drv.flush_cb = displayFlush;
        disp_drv.draw_buf = &draw_buf;
        display = lv_disp_drv_register(&disp_drv);

        // Setup & Initialize the input device driver
        static lv_indev_drv_t indev_drv;
        lv_indev_drv_init(&indev_drv);
        indev_drv.type = LV_INDEV_TYPE_POINTER;
        indev_drv.read_cb = touchpadRead;
        
        // Set input device polling period (default might be too slow or disabled)
        indev_drv.read_timer = NULL; // Let LVGL create its own timer
        
        lv_indev_t *indev = lv_indev_drv_register(&indev_drv);
        
        if (indev) {
            Serial.println("LVGL input device registered successfully");
            Serial.printf("Input device pointer: %p\n", indev);
            
            // Ensure the input device is set as the active one
            lv_indev_set_group(indev, lv_group_get_default());
            Serial.println("Input device linked to default group");
        } else {
            Serial.println("ERROR: Failed to register LVGL input device!");
        }
        
        Serial.println("LVGL initialized with ArduinoGFX backend");
    }
    
    // Display callback to flush the buffer to screen
    void displayFlush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
        uint32_t w = lv_area_get_width(area);
        uint32_t h = lv_area_get_height(area);

        if (current_rotation & 1) {
            // GFX 1.4.7's rotated bitmap helpers have edge offset errors.
            // Its pixel rotation uses the correct width/height minus one.
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    gfx->writePixelPreclipped(area->x1 + x, area->y1 + y,
                                             color_p[y * w + x].full);
                }
            }
        } else {
            gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)color_p, w, h);
        }
        // Compose all LVGL rectangles before transferring the complete canvas.
        // Direct partial panel transfers produced corrupted output on this board.
        if (lv_disp_flush_is_last(disp)) gfx->flush();

        lv_disp_flush_ready(disp);
    }

    // Touchpad callback to read the touchpad
    void touchpadRead(lv_indev_drv_t *indev_driver, lv_indev_data_t *data) {
        uint16_t touchX, touchY;
        bool currently_touched = touch.touched();
        
        if (currently_touched) {
            // Reset backlight timeout and turn backlight on if it was off
            resetBacklightTimeout();
            if (!backlight_on) {
                turnOnBacklight();
                backlight_on = true;
            }
            
            // Handle touch wake from light sleep first
            App::handleTouchWake();
            
            // No wake grace period needed for continuous monitoring
            
            // Read touched point from touch module
            touch.readData(&touchX, &touchY);

            // Set the coordinates (LVGL will handle object detection and events automatically)
            data->point.x = touchX;
            data->point.y = touchY;
            data->state = LV_INDEV_STATE_PRESSED;
            last_x = touchX;
            last_y = touchY;
            
            // // Simple debug output for new touches
            // if (!last_touch_state) {
            //     Serial.printf("Touch: X=%d, Y=%d\n", touchX, touchY);
            // }
        } else {
            data->state = LV_INDEV_STATE_RELEASED;
        }
        
    }
    
    // QR Code display function using LVGL QR code library
    void displayQRCode(const String& invoice) {
        Serial.println("=== Display::displayQRCode starting ===");
        Serial.println("Free heap: " + String(ESP.getFreeHeap()));
        Serial.println("Invoice length: " + String(invoice.length()));
        
        if (qr_canvas == nullptr || !lv_obj_is_valid(qr_canvas)) {
            Serial.println("ERROR: QR canvas not available");
            displayInvoiceTextFallback(invoice);
            return;
        }
        
        // Safety check - ensure invoice is not empty
        if (invoice.length() == 0) {
            Serial.println("ERROR: Empty invoice string");
            displayInvoiceTextFallback(invoice);
            return;
        }
        
        // Calculate QR code size - LVGL handles sizing automatically
        uint16_t qr_size = 280; // QR pixel size
        
        Serial.printf("Creating LVGL QR code with size %dx%d for %d character invoice\n", 
                     qr_size, qr_size, invoice.length());
        
        // Create LVGL QR code object with all parameters
        lv_obj_t* qr = lv_qrcode_create(qr_canvas, qr_size, lv_color_black(), lv_color_white());
        if (qr == nullptr) {
            Serial.println("ERROR: Failed to create LVGL QR code object");
            displayInvoiceTextFallback(invoice);
            return;
        }
        
        // Set QR code data - LVGL handles all the complexity
        lv_res_t result = lv_qrcode_update(qr, invoice.c_str(), invoice.length());
        if (result != LV_RES_OK) {
            Serial.printf("ERROR: Failed to update QR code data, result: %d\n", result);
            lv_obj_del(qr);
            displayInvoiceTextFallback(invoice);
            return;
        }
        
        // Center the QR code in the canvas
        lv_obj_center(qr);
        
        // Hide spinner and text label since we have QR code
        lv_obj_t* spinner = UI::getInvoiceSpinner();
        if (spinner != nullptr && lv_obj_is_valid(spinner)) {
            lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        }
        
        lv_obj_t* label = UI::getInvoiceLabel();
        if (label != nullptr && lv_obj_is_valid(label)) {
            lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
        }
        
        // Show QR canvas
        lv_obj_clear_flag(qr_canvas, LV_OBJ_FLAG_HIDDEN);
        
        Serial.println("QR code successfully created and displayed using LVGL");
    }

    // Fallback function to display invoice as text
    void displayInvoiceTextFallback(const String& invoice) {
        lv_obj_t* label = UI::getInvoiceLabel();
        if (label == nullptr || !lv_obj_is_valid(label)) {
            return;
        }
        
        // Enhanced display for long invoices that can't be QR encoded
        String displayText;
        if (invoice.length() > 300) {
            displayText = "⚡ LIGHTNING INVOICE ⚡\n";
            displayText += String(invoice.length()) + " characters\n\n";
            displayText += "FULL INVOICE:\n";
            displayText += invoice;
            displayText += "\n\n📱 PAYMENT OPTIONS:\n";
            displayText += "• Copy invoice text\n";
            displayText += "• Use NFC/Bluetooth\n"; 
            displayText += "• Manual wallet paste\n\n";
            displayText += "⚠️ Too long for QR display";
        } else {
            displayText = "⚡ Lightning Invoice:\n\n";
            displayText += invoice;
            displayText += "\n\n📱 Scan with Lightning wallet";
        }
        
        lv_label_set_text(label, displayText.c_str());
        lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_width(label, 280);
        
        // Hide spinner
        lv_obj_t* spinner = UI::getInvoiceSpinner();
        if (spinner != nullptr && lv_obj_is_valid(spinner)) {
            lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        }
        
        // Hide QR canvas since we're not using it
        if (qr_canvas != nullptr && lv_obj_is_valid(qr_canvas)) {
            lv_obj_add_flag(qr_canvas, LV_OBJ_FLAG_HIDDEN);
        }
        
        Serial.println("Text fallback display configured for long invoice");
    }
    
    // Getters and accessors
    void setQRCanvas(lv_obj_t* canvas) {
        qr_canvas = canvas;
    }
    
    void turnOffBacklight() {
        Serial.println("Turning off display backlight");
        digitalWrite(TFT_BL, LOW);
        backlight_on = false;
    }
    
    void turnOnBacklight() {
        Serial.println("Turning on display backlight");
        digitalWrite(TFT_BL, HIGH);
        backlight_on = true;
    }

    /**
     * @brief Turn on backlight for signing event with reduced backlight turn off timeout
     * 
     */
    void turnOnBacklightForSigning() {
        if (!Settings::getWakeScreenOnSigning()) return;
        Serial.println("Turning on backlight for signing event");
        turnOnBacklight();
        resetBacklightTimeout();
        last_activity_time -= (BACKLIGHT_TIMEOUT - EVENT_SIGNING_BACKLIGHT_TIMEOUT);
    }
    
    // Backlight timeout management functions
    void initBacklightTimeout() {
        last_activity_time = millis();
        backlight_on = true;
        Serial.println("Backlight timeout initialized - 60 second timeout");
    }
    
    void resetBacklightTimeout() {
        last_activity_time = millis();
    }
    
    void checkBacklightTimeout() {
        if (backlight_on && (millis() - last_activity_time > BACKLIGHT_TIMEOUT)) {
            Serial.println("Backlight timeout reached - turning off backlight");
            turnOffBacklight();
        }
    }
    
}
