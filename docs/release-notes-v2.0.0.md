# Nostr Remote Signer v2.0.0

This release brings multi-relay signing, WiFi QR setup and per-client signing
permissions to the Guition JC3248W535 ESP32-S3 touchscreen signer.

## Upgrading from v1.x

- **PIN** — On first use, or if you still use the factory PIN `1234`, choose
  and confirm a new PIN of at least four digits on the device. The signer
  starts after you tap **Save PIN**. Existing custom PINs carry over.
- **Hotspot password** — The signer replaces the factory password with a
  random 16-character password and saves it for future sessions. Existing
  custom passwords carry over.
- **Relays** — New installations and devices using the former default
  `wss://relay.nostrconnect.com` now use `wss://nrs.primal.net` and
  `wss://relay.nip46.com`. A custom relay stays in place. To switch to the
  new pair, select **Fill in default relays** and **Save configuration** in
  the portal. Leave the private key field blank to keep your saved key.
- **Client permissions** — Clients imported from the legacy authorization
  list keep automatic signing enabled. Review them in **Settings → Authorized
  Clients** if you want to require confirmation or restrict event kinds.

If an existing client no longer shares a relay with the signer, scan
**Pairing QR** in that client to reconnect.

## Signing and relays

- Configure one to three `wss://` relays. Signing continues when one relay
  drops out and another stays connected. The signer handles the same request
  only once when it arrives on multiple relays.
- Pairing links include all configured relays. Authorized NIP-46 clients can
  request the current list with `switch_relays`.
- Choose which event kinds each client can sign and which it can sign
  automatically. Review client names, first connection times and permissions
  in **Authorized Clients**.
- Approval prompts show the client name when available, the event kind and
  a content preview. The signed event history shows readable names for known
  event kinds.
- Manual requests always wake the screen. You can disable screen wake for
  automatic signing in **Device Settings**.

## WiFi and touchscreen

1. Open **Settings → Key and Relay Settings** and enter your PIN.
2. Scan the **WiFi QR code** with your phone's camera to join the hotspot.
   If the portal does not open automatically, visit `http://192.168.4.1`.
3. Save your changes and tap **Exit AP Mode** to reconnect the signer to WiFi.
   The separate **Pairing QR** connects a Nostr app to the signer.

The settings screens support all four display orientations. This release
fixes empty WiFi scan results, repeated letters on the password keyboard
and garbled portal text. Use **Show password** to check your entry before
connecting.

## For developers

PlatformIO now fetches [Arduino Nostr 2.0.0](https://github.com/lnbits/arduino-nostr/releases/tag/2.0.0)
from its release tag. The signer supports NIP-44 and retains NIP-04
compatibility for legacy clients. The regression suite covers encrypted
requests, relay outages, duplicate delivery, touch input and saved settings.
