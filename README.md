# Nostr Remote Signer Device

A hardware Nostr remote signer implementing NIP-46 (Nostr Connect) protocol for secure event signing

[v2.0.0 release notes and upgrade instructions](docs/release-notes-v2.0.0.md)

## Overview

This is a hardware-based Nostr remote signer built for the Guition JC3248W535 3.5" ESP32-S3 development board with touch screen display. The device implements the NIP-46 (Nostr Connect) protocol to provide secure remote signing services for Nostr events while keeping private keys isolated on the hardware device.

## Features

- **NIP-46 Remote Signer**: Secure implementation of Nostr Connect protocol
- **Touch Screen Interface**: 320x480 color touchscreen for user interaction
- **Hardware Key Storage**: Private keys stored securely on device
- **Client Authorization**: Manual approval system for connecting applications
- **Event Signing Confirmation**: Ask each time or approve events by client and kind
- **WiFi Connectivity**: Connect to Nostr relays via WiFi
- **PIN Protection**: Secure access to settings and configuration
- **Power Management**: Light sleep after a short period of inactivity and deep sleep mode after a longer period of inactivity
- **Real-time Status**: Connection status and signing request notifications

## Hardware Requirements

- Guition JC3248W535 3.5" ESP32-S3 development board with touch screen display (320x480)
- Power supply (USB or battery)

## Getting Started

### Prerequisites

- [PlatformIO](https://platformio.org/) installed
- Guition JC3248W535 3.5" touch screen display (320x480)

### Building and Flashing

The project pins Espressif32 6.12.0 / Arduino ESP32 2.0.17. The display
library is not compatible with the changed SPI API in Arduino 3.3.11.
Use the checked-in configuration for both terminal and editor builds.

PlatformIO fetches [Arduino Nostr 2.0.0](https://github.com/lnbits/arduino-nostr/releases/tag/2.0.0)
from the `2.0.0` release tag. Run `pio run` with Git
installed. Keep `lib/` free of other Nostr copies so they cannot shadow
`<Nostr.h>`. The [v2 migration guide](https://github.com/lnbits/arduino-nostr/blob/2.0.0/docs/migration.md)
describes the library API and the opt-in legacy support.

Upload writes only the currently selected application slot after validating
the installed partition table and image size. It preserves settings, boot
metadata and data partitions. A board with no valid OTA layout needs separate
initial provisioning; this uploader refuses to guess a layout.

```bash
# Clone the repository
git clone <repository-url>
cd <repository-directory>

# Build the project
pio run

# Upload to device
pio run --target upload

# Monitor serial output
pio device monitor
```

### Documentation

```bash
# Generate documentation
pio run -t docs
```

### Initial Setup

1. On first boot, enter the same PIN twice and tap **Save PIN**. Use at least four digits. Devices with the former factory PIN also require setup. Existing custom PINs are retained.
2. Open **Settings → WiFi Settings**, choose your network and connect.
3. Open **Key and Relay Settings** and enter the PIN. Scan the WiFi QR code with your phone's camera and accept the prompt to join the hotspot. You can also enter the displayed network name and password manually. If the portal does not open, visit `http://192.168.4.1` while connected to the hotspot.
4. Enter a 64-character hex private key, or leave it blank to keep the existing key. The portal never fills the form with the saved private key.
5. Check the relay list, save the configuration and tap **Exit AP Mode**. The signer reconnects to WiFi and waits for time sync before connecting to relays.
6. Open **Pairing QR** and scan it with the client app. Approve the connection on the device and choose the client's signing policy.

The signer generates a random 16-character hotspot password once and stores it
in Preferences. It also replaces the old factory password on upgrade. A custom
password remains in use. Changing it in **Device Settings** takes effect the next
time the hotspot starts.

Back hides the WiFi QR code and leaves the hotspot running. Reopen **Key and
Relay Settings** with your PIN to see it again. **Exit AP Mode** turns off the
hotspot. The separate **Pairing QR** connects a Nostr client to the signer.

### Signer relays

New installations use `wss://nrs.primal.net` and `wss://relay.nip46.com`, two
of [Amber's default app relays](https://github.com/greenart7c3/Amber/blob/master/app/src/main/java/com/greenart7c3/nostrsigner/models/AmberSettings.kt).
Upgrading the old factory relay selects this pair. An existing custom relay stays
on its own until you edit the list. To switch to the pair, select **Fill in default relays**
and **Save configuration** in the portal. Save one to three distinct
`wss://` URLs of up to 192 bytes each. Each relay receives the same encrypted
reply and can see the event's routing metadata.

Pairing links include every configured relay. Authorized clients can request the
current list using [NIP-46](https://github.com/nostr-protocol/nips/blob/master/46.md)
`switch_relays`. Keep a shared relay during migrations or pair again if the old
relay is unreachable. See the [NIP-89 discovery proposal](docs/nip89-discovery.md)
for the separate, optional publication of signer application metadata.

### Usage

**Connecting Applications:**
1. Applications use the bunker URL to initiate NIP-46 connections
2. Device prompts for user authorization of new connections
3. Approved applications are stored in authorized clients list

**Signing Events:**
1. Connected applications send signing requests via NIP-46
2. Device displays event details and prompts for user confirmation
3. Approve or reject the request unless the client policy already allows automatic signing
4. Private key never leaves the device

## Architecture

The application uses a modular architecture with the following components:

- **App**: Central coordinator managing all modules
- **Display**: LVGL-based UI with Arduino GFX driver
- **WiFi**: Network connectivity management
- **RemoteSigner**: NIP-46 protocol implementation and event signing
- **Settings**: Persistent configuration storage
- **UI**: User interface screens and interactions

## Development

Built with:
- PlatformIO Arduino framework
- LVGL graphics library
- Arduino GFX display driver
- Arduino Nostr v2 for verified relay events, encryption and signing
- ArduinoJson for NIP-46 requests, responses and saved client policies

### Nostr checks

After `pio run`, use a C++11 compiler, CMake and OpenSSL for the host checks.
Set `MBEDTLS_DIR` to a host Mbed TLS installation prefix to include the legacy
payload decryption tests.

```sh
sh tests/run_json_performance.sh
sh tests/run_client_policy.sh
sh tests/run_relay_reliability.sh
```

For the local TLS exchange with an independent Nostr client, install the test
dependencies from the PlatformIO checkout and run the following commands with Node.js 22.

```sh
npm ci --prefix .pio/libdeps/esp32-s3-n16r8v/Nostr/tests/relay --ignore-scripts
sh tests/run_relay_reliability.sh --interop
```

The exchanges use synthetic identities and temporary localhost relays. They
check both signatures, NIP-44, fragmentation, replay filtering, reconnects,
mixed receipts, a missing acknowledgement and continued service after losing a relay. The [benchmark guide](crypto-benchmark/README.md)
covers the separate on-board regression target.

### Code Quality and Analysis

#### Finding Unused Functions

To analyze the codebase for unused functions, use cppcheck:

```bash
# Install cppcheck (macOS with Homebrew)
brew install cppcheck

# Run analysis to find unused functions
cppcheck --enable=unusedFunction src/

# For more detailed analysis with all checks
cppcheck --enable=all --inconclusive src/
```

This will identify functions that are defined but never called, helping keep the codebase clean and reducing binary size.

## License

MIT License
