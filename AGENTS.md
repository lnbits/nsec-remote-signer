# AGENTS.md

This file provides guidance to Codex (Codex.ai/code) when working with code in this repository.

## Project Overview

This is a **Nostr Remote Signer device** built for the ESP32-S3 Guition JC3248W535 touch screen display. The device implements NIP-46 (Nostr Connect) protocol to provide secure remote signing services for Nostr events while keeping private keys isolated on the hardware device.

**Key Features:**
- NIP-46 (Nostr Connect) remote signer implementation  
- Hardware-isolated private key storage
- Touch screen interface for user confirmation
- Client authorization management
- Event signing with user approval
- WiFi connectivity for Nostr relay communication

**Technology Stack:**
- ESP32-S3 with PlatformIO/Arduino framework
- LVGL graphics library with LovyanGFX display driver
- Custom Nostr protocol implementation (NIP-01, NIP-44, NIP-46)
- WebSocket communication for relay connections
- Secp256k1 cryptography for Schnorr signatures

## Development Commands

### Build and Upload
```bash
# Build the project
pio run

# Upload to device
pio run --target upload

# Monitor serial output  
pio device monitor

# Build and upload in one command
pio run --target upload && pio device monitor
```

### Code Quality and Analysis
```bash
# Run cppcheck analysis (configured in platformio.ini)
pio check

# Find unused functions with cppcheck
cppcheck --enable=unusedFunction src/

# More detailed analysis
cppcheck --enable=all --inconclusive src/
```

### Documentation
```bash
# Generate Doxygen documentation
pio run -t docs

# Clean generated docs
pio run -t cleandocs

# View generated docs (opens docs/html/index.html)
```

### MicroPython Board Bring-Up Notes
```bash
# The experimental MicroPython-oriented board bring-up lives here
cd micropython-project

# Use the wrapper so PlatformIO uses a temporary core dir
./scripts/pio.sh run --target upload

# Quick config sanity check
./scripts/pio-project-config.sh

# Non-interactive serial log capture for environments where
# `pio device monitor` fails because of TTY handling
./scripts/serial-log.sh --port /dev/cu.usbmodem1101 --duration 8 --toggle-dtr
```

Notes:
- `micropython-project` is a separate experimental scaffold for the same JC3248W535 board and should be treated as board bring-up code, not as part of the remote signer app.
- While experimenting there, prefer `./scripts/pio.sh` over direct `platformio` invocation because it sets `PLATFORMIO_CORE_DIR=/private/tmp/pio-core`.
- For serial debugging in Codex, prefer `./scripts/serial-log.sh` over `pio device monitor`.

## Architecture Overview

The application uses a **modular architecture** with clear separation of concerns:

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

### Core Modules

**App (`src/app.cpp`)** - Central coordinator managing all modules, application state, and power management with deep sleep functionality.

**Display (`src/display.cpp`)** - Hardware display driver and LVGL integration with custom LGFX driver for ST7796 display and FT5x06 touch controller.

**UI (`src/ui.cpp`)** - User interface screens and interaction handling, implementing multiple screen states for keypad, settings, WiFi configuration, etc.

**WiFiManager (`src/wifi_manager.cpp`)** - WiFi connection management with AP mode for device configuration, network scanning, and credential storage.

**RemoteSigner (`src/remote_signer.cpp`)** - NIP-46 protocol implementation handling client authorization, event signing, and secure WebSocket communication with Nostr relays.

**Settings (`src/settings.cpp`)** - Persistent configuration storage using ESP32 Preferences with PIN-based security.

### Key Libraries

**Nostr Protocol (`lib/nostr/`)** - Custom implementation including:
- `nip19.cpp` - Bech32 encoding/decoding
- `nip44/` - Encryption for secure messaging  
- `nostr.cpp` - Event creation and verification

**TFT_eSPI (`lib/TFT_eSPI/`)** - Enhanced display driver with touch support and hardware-specific optimizations.

**AES (`lib/aes/`)** - Cryptographic functions for secure communication.

## Hardware Configuration

**Device:** ESP32-S3 Guition JC3248W535 with 3.5" touch screen display (320x480)
- GPIO 12: Wake-up button for deep sleep
- Display: Parallel 8-bit bus (ST7796)  
- Touch: I2C (FT5x06)
- WiFi: Built-in ESP32 radio

## Data Flow Examples

**Client Connection:**
```
Client app → NIP-46 connect request → RemoteSigner::handleConnect() → 
UI authorization prompt → User approval → RemoteSigner::sendResponse() → Client authorized
```

**Event Signing:**
```
Authorized client → NIP-46 sign_event → RemoteSigner::handleSignEvent() → 
UI signing confirmation → User approval → Event signed → Encrypted response
```

**WiFi Configuration:**
```
UI (WiFi screen) → WiFiManager::startScan() → UI (network list) → 
WiFiManager::startConnection() → App::notifyWiFiStatusChanged() → RemoteSigner::connectToRelay()
```

## Security Features

- **secp256k1 key pairs** for Nostr identity and event signing
- **NIP-44 encryption** for all client communications  
- **Hardware-isolated private keys** never leave the device
- **PIN protection** for settings access
- **Client authorization** requiring user approval for each connection
- **Event signing confirmation** requiring user approval for each request

## Key Dependencies

- `lovyan03/LovyanGFX@^0.4.14` - Display driver
- `lvgl/lvgl@^8.1.0` - GUI framework  
- `lnbits/Nostr@^0.2.0` - Nostr protocol implementation
- `micro-bitcoin/uBitcoin` - Bitcoin cryptographic functions
- `bblanchon/ArduinoJson@^6.21.0` - JSON processing
- `links2004/WebSockets@^2.3.7` - WebSocket client
