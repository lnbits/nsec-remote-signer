# Nostr Remote Signer Device Architecture

## Project Overview

This is a **Nostr Remote Signer device** built for the ESP32-S3 Guition JC3248W535 touch screen display. The device implements NIP-46 (Nostr Connect) protocol to provide secure remote signing services for Nostr events while keeping private keys isolated on the hardware device.

### Key Features
- NIP-46 (Nostr Connect) remote signer implementation
- Hardware-isolated private key storage
- Touch screen interface for user confirmation
- Client authorization management
- Event signing with user approval
- WiFi connectivity for Nostr relay communication
- Real-time signing request notifications

### Technology Stack
- **Device**: ESP32-S3 Guition JC3248W535 with 3.5" touch screen display (320x480)
- **GUI Framework**: LVGL (Light and Versatile Graphics Library)
- **Display Driver**: LovyanGFX
- **Protocols**: Nostr (NIP-01, NIP-44, NIP-46), WebSocket, NTP
- **Cryptography**: Secp256k1 with Schnorr signatures, NIP-44 encryption

---

## Architecture Overview

The application follows a **modular architecture** with clear separation of concerns. The `App` namespace serves as the central coordinator, managing initialization, inter-module communication, and application lifecycle.

```
┌─────────────────┐
│      App        │  ← Central coordinator
│   (app.cpp)     │
└─────┬───────────┘
      │
┌─────┴───────────────────────────────────────┐
│  Module Layer                               │
├─────────┬─────────┬─────────┬─────────┬──────────────┐
│Display  │Settings │WiFiMgr  │   UI    │RemoteSigner  │
│         │         │         │         │              │
└─────────┴─────────┴─────────┴─────────┴──────────────┘
```

---

## File Structure and Module Descriptions

### Core Application Files

#### `src/main.cpp`
**Entry point and main loop controller**
- Initializes the entire application via `App::init()`
- Runs the main event loop processing LVGL and application modules
- Manages legacy WiFi connection timeouts and status checking
- Creates task communication queues for modular operation

**Key Functions:**
- `setup()`: System initialization and module startup
- `loop()`: Main application event loop
- `wifi_main_status_updater_cb()`: WiFi connection timeout handling

#### `src/app.cpp` / `src/app.h`
**Central application coordinator and state manager**
- Coordinates initialization and cleanup of all modules
- Manages application state transitions and error handling
- Implements deep sleep power management with GPIO wake-up
- Provides inter-module communication via event callbacks
- Handles system health monitoring and status reporting

**Key Functions:**
- `init()`: Initialize all modules in dependency order
- `run()`: Main application loop with health checks
- `notifyWiFiStatusChanged()`: Coordinate WiFi state changes
- `notifyNWCStatusChanged()`: Handle NWC connection events
- `enterSleepMode()`/`exitSleepMode()`: Power management
- `checkModuleHealth()`: System diagnostics

**Power Management:**
- Configures GPIO 12 as wake-up pin
- Implements 30-second inactivity timeout
- Handles wake-up reason detection and display backlight control

### Display and UI Modules

#### `src/display.cpp` / `src/display.h`
**Hardware display driver and LVGL integration**
- Custom LGFX driver implementation for WT32-SC01
- Configures ST7796 display controller and FT5x06 touch controller
- Provides LVGL display and input device callbacks
- Manages display backlight and power states
- Implements QR code rendering for Lightning invoices

**Key Functions:**
- `init()`: Hardware initialization and LVGL setup
- `displayFlush()`: LVGL display callback
- `touchpadRead()`: LVGL touch input callback
- `displayQRCode()`: Lightning invoice QR code generation
- `turnOffBacklight()`/`turnOnBacklight()`: Power management

#### `src/ui.cpp` / `src/ui.h`
**User interface screens and interaction handling**
- Implements multiple screen states (keypad, settings, WiFi, etc.)
- Creates and manages LVGL UI elements and layouts
- Handles user input events and navigation
- Manages invoice overlay display and payment confirmation
- Provides message dialogs and status updates

**Screen Types:**
- `SCREEN_KEYPAD`: Main payment amount entry screen
- `SCREEN_SETTINGS`: Configuration and preferences
- `SCREEN_WIFI`: WiFi network selection and management
- `SCREEN_WIFI_PASSWORD`: Network password entry
- `SCREEN_INFO`: System information and diagnostics

**Key Functions:**
- `createKeypadScreen()`: Main POS interface
- `createInvoiceOverlay()`: Payment QR code display
- `updateInvoiceDisplay()`: Real-time invoice updates
- `showPaymentReceived()`: Payment confirmation UI

### Connectivity Modules

#### `src/wifi_manager.cpp` and WiFi settings

The WiFi worker serializes scans and connection attempts. While the user browses
networks, the main task suspends its recovery timer. During each scan,
[`wifi_scan.h`](src/wifi_scan.h) also pauses Arduino's automatic retries.
If a pending join blocks the scan, the worker cancels that join and retries once.
It keeps established connections and saved credentials. The screen distinguishes
a scan error from a successful scan that found no networks.

The WiFi password form masks the password by default and again on submission.
[`wifi_keyboard.h`](src/wifi_keyboard.h) enters printable characters on release
and reapplies this behavior after layout changes. Backspace still repeats.
The password is saved to Preferences after a successful connection.

The separate configuration access point serves the Nostr key and relay form.

#### `src/remote_signer.cpp` and the signer workers

The main task loads the two identities, starts SNTP and enforces persisted
client permissions. The device public key identifies the bunker. The user
public key identifies the author of events returned by `sign_event`.

- `src/relay_worker.cpp` owns one `Nostr::Client`. Once WiFi and the system
  clock are ready, it monitors every primary in a `Nostr::RelayPool`. Each
  subscription requests live kind 24133 events with the device's `p` tag.
  V2 handles TLS, framing, signature verification and per-relay reconnection.
  Losing one relay leaves approvals active while another subscription works.
- The verified event callback checks the recipient, a time window of five
  minutes past to one minute future and a 32-ID replay history. It copies the
  sender, timestamp and ciphertext before returning. The main task checks
  freshness again when dequeuing a request.
- `src/crypto_worker.cpp` owns the loaded `Nostr::Key` objects. It decrypts
  requests with the device key. The main task parses the NIP-46 JSON and
  applies the client policy. A signing job owns the event document displayed
  for approval. `src/signer_protocol.h` converts its tags to the arrays used
  by `Nostr::signEvent` without reinterpreting content or tag values.
- The worker encrypts the response to the client and signs a kind-24133 event
  with the device key. The relay task publishes that event across the pool.
  It collects one result per destination and reports a single outcome to the
  UI. After the first positive `OK`, remaining writes get up to 1.5 seconds.
  Without a positive receipt the job has a 30-second deadline. Acceptance by
  a relay does not confirm receipt by the client.
- Session, identity and permission revisions cancel obsolete approvals and
  queued replies. The crypto worker prunes idle peer keys and clears its
  caches on invalidation.

The PSRAM profile reserves three 144 KiB receive buffers. This preserves the
existing complete-message budget including the relay envelope. Decrypted
requests are limited to 100,000 bytes with a separate 128 KiB ArduinoJson
pool limit. A signed event supports up to 64 nonempty tags and 256 fields
including one terminator per tag. Embedded NULs are rejected before signing.

NIP-44 is the default transport even when an RPC asks for NIP-04 operations.
A verified legacy request receives a legacy response. The build enables
`NOSTR_ENABLE_NIP04` for v2 encryption. V2’s NIP-04 decrypt API requires a
signed kind-4 event. For the bare ciphertext supplied by `nip04_decrypt` and
legacy kind-24133 envelopes, `src/nip04_payload.h` uses `Key::sharedSecret`
with the ESP32 Mbed TLS Base64 and AES-CBC APIs.

### Configuration and Storage

The signer stores an ordered JSON array in `signer/relay_urls`. When absent,
the legacy `relay_url` is read and the old factory value maps to the new pair.
The QR, portal, device information screen and `switch_relays` use the same list.
An invalid saved list leaves relay connections disabled until corrected.

First use enters `APP_STATE_PIN_SETUP` before the WiFi or signer workers start.
Existing custom PINs stay in `pin-config/pin`. With WiFi enabled, the device
uses the [ESP32-S3 hardware RNG](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/random.html)
to generate a missing or obsolete AP password and saves it in
`shop-config/ap_password`. The portal stays off if no valid password can be loaded or saved.

#### `src/settings.cpp` / `src/settings.h`
**Application settings and persistent storage**
- Manages device configuration using ESP32 Preferences
- Handles AP password, signing screen wake preference, and PIN protection
- Provides PIN-based security for settings access
- Integrates with UI module for settings screens
- Supports factory reset functionality

**Key Functions:**
- `loadFromPreferences()`: Loads device settings and PIN
- `saveAPPassword()` / `saveWakeScreenOnSigning()`: Independent, checked writes in `src/device_settings.cpp`
- `setCurrentPin()` / `verifyPin()`: Checked PIN persistence and access control in `src/pin_settings.cpp`
- `resetToDefaults()`: Factory reset

#### `src/config.h`
**System constants and configuration definitions**
- Display resolution and buffer size constants
- WiFi timeout and connection parameters
- Screen state enumeration
- Hardware-specific configurations

### Nostr dependency

The [PlatformIO configuration](platformio.ini) selects the
[Arduino Nostr v2 branch](https://github.com/lnbits/arduino-nostr/tree/codex/arduino-nostr-v2).
Its bundled libsecp256k1 supplies Schnorr signing and verification. Only the
historical benchmark environments compile the pre-v2 Nostr sources.

---

## Data Flow and Module Interactions

### 1. **Application Startup**
```
main.cpp → App::init() → Display::init() → Settings::init() → PIN setup if required → WiFiManager::init() → UI::init() → RemoteSigner::init()
```

### 2. **Client Connection Flow**
```
Client application → NIP-46 connect request → RemoteSigner::handleConnect() → 
UI authorization prompt → Save client policy → CryptoWorker → RelayWorker
```

### 3. **Event Signing Flow**
```
Authorized client → NIP-46 sign_event request → RemoteSigner::handleSignEvent() → 
Client policy and optional approval → User signature → Encrypted device-signed response
```

### 4. **WiFi Configuration Flow**
```
UI (WiFi screen) → WiFiManager::startScan() → UI (network list) → 
WiFiManager::startConnection() → App::notifyWiFiStatusChanged() → RemoteSigner::connectToRelay()
```

### 5. **Settings Management Flow**
```
UI switch / password editor → Settings::saveWakeScreenOnSigning() / saveAPPassword() →
Persist value → Update active setting on success, retain previous value on failure
```

---

## Communication Protocols

### NIP-46 (Nostr Connect) Protocol
- **WebSocket connection** to Nostr relay servers
- **Encrypted messaging** using NIP-44 encryption
- **Event types**: Kind 24133 for remote signer requests and responses
- **Method support**: connect, sign_event, get_public_key, switch_relays, ping, nip04/nip44 encrypt/decrypt

### Nostr Protocol Integration
- **Event signing** with secp256k1 Schnorr signatures
- **Real-time communication** via WebSocket connections to relays
- **Client authorization** with persistent storage of approved clients

### External APIs
- **NTP synchronization** for accurate timestamps
- **HTTPS requests** for secure API communication

---

## Hardware Configuration

### ESP32 Pin Mapping
- **GPIO 12**: Wake-up button for deep sleep
- **Display interface**: Parallel 8-bit bus (ST7796)
- **Touch interface**: I2C (FT5x06)
- **WiFi**: Built-in ESP32 radio

### Power Management
- **Deep sleep mode** with GPIO wake-up
- **Display backlight control** for power saving
- **30-second inactivity timeout** (configurable)
- **RTC GPIO configuration** for wake-up functionality

---

## Security Features

### Cryptographic Security
- **secp256k1 key pairs** for Nostr identity and event signing
- **NIP-44 encryption** by default, with explicit legacy NIP-04 support
- **Hardware-isolated private keys** never leave the device
- **PIN protection** for settings access
- **Secure storage** of credentials in ESP32 Preferences

### Network Security
- **HTTPS/WSS connections** for all external communications
- **Encrypted Nostr messaging** using NIP-44 standard
- **Client authorization** requiring user approval for each connection
- **Event signing confirmation** governed by per-client and per-kind approval settings

---

## Development and Build

### PlatformIO Configuration
- **ESP32 development board** target
- **Arduino framework** with ESP-IDF components
- **Library dependencies** managed via platformio.ini
- **Build flags** for debugging and optimization

### Key Dependencies
- `moononournation/GFX Library for Arduino@1.4.7` drives the display.
- `lvgl/lvgl@^8.1.0` provides the UI.
- `lnbits/arduino-nostr` on `codex/arduino-nostr-v2` supplies relay and cryptographic operations.
- `bblanchon/ArduinoJson@^6.21.0` handles application JSON.
