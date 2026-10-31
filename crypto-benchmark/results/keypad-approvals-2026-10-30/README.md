# Keypad input and approval choices — 30 October 2026

Follow-up on `codex/nip44-signing-improvements`. The earlier signing/backend,
NIP-04, queue and relay work is retained. The crypto source hashes match the
previous validated implementation.

## PIN input correction

The touch callback polls LVGL at 1 ms. The old AXS15231B driver treated an interrupt
as a pressed state and returned released on any poll without a new interrupt.
A held contact therefore became alternating pressed/released states as reports
arrived. It also ignored the report's finger count and lift event, accepted short
I2C reads as zero-filled coordinates, and defined the event bits incorrectly.
LVGL's default numeric map additionally permits long-press repetition on digits.

The driver now retains the actual contact state between reports and polls an
active contact to recover a missed release interrupt. It checks I2C transactions,
interprets zero fingers/lift as release, and takes event bits from bits 7:6.
Controller reads are paced to at most one per 10 ms; a fresh contact is handled
without a PIN debounce delay. Brief I2C errors preserve state, with a 100 ms
fail-safe bound on an unavailable controller. Coordinates are updated only for a
valid contact. The existing command, calibration, rotation and global LVGL event
configuration are preserved.

All three PIN numeric keyboards (PIN management, setup/client-settings PIN
verification and pairing-QR PIN verification) use the same digit-only NO_REPEAT
configuration. Digits still insert on press; backspace/navigation repetition and
ordinary keyboards retain their existing behavior. No blanket event suppression
or arbitrary inter-tap lockout was added.

Reference: Espressif's [AXS15231B touch driver](https://github.com/espressif/esp-iot-solution/blob/master/components/display/lcd/esp_lcd_axs15231b/esp_lcd_axs15231b.c)
identifies the finger-count and high event-bit layout. The installed LVGL 8.4.0
`lv_btnmatrix.c`/`lv_keyboard.c` provide the actual event/repeat behavior exercised
by the tests.

## Persistent approval choices

- New-client pairing offers **Pair (ask each time)**, **Approve all events**, and
  **Reject**. Every new client reaches this choice, including a valid-bunker-secret
  connection; already authorized clients retain their existing access. Approve
  all sets automatic `sign_event` approval and unrestricted allowed kinds for
  that new client. It does not expand the existing method-authorization model.
- Individual signing review offers **Approve**, **Always approve**, and **Reject**.
  Always approve records only the displayed client's displayed kind and signs
  that pending event. It does not enable global automatic signing or alter
  allowed-kind restrictions. Allowed-kind denial takes precedence over both
  automatic-all and per-kind approval.
- Client policies store `auto_kinds` separately from `auto` and `kinds`. Missing
  `auto_kinds` in older structured records migrates to none; legacy pipe-list
  migration still retains automatic-all for existing authorized clients.
- Client settings show allowed kinds and per-kind automatic approvals separately,
  with save, reset-per-kind, revocation and back controls. Reset does not change
  the allowed kinds or global automatic switch.
- Persistent grants write the client-policy record successfully before continuing.
  Failure restores the provisional policy, returns an error and signs nothing.
  Client-policy writes do not rewrite signing keys or WiFi credentials. All
  choices retain pending request/peer/kind binding and session, identity,
  permission and callback-token checks. A per-kind grant may continue only its
  explicitly approved request across its own permission revision; concurrent
  session changes still cancel it. Queued/stale work is invalidated as before.

## Validation

- `tests/run_touch_keypad.sh`: actual production driver with a fake I2C bus, then
  real installed LVGL with the production driver and PIN helper. Covers IRQ gaps,
  periodic contact reports, explicit/missed lift IRQs, prompt insertion, a held
  digit, ten fast distinct taps, short/NACK reads, bounded failure release,
  malformed reports, event bits, clock wrap, repeating backspace and unchanged
  ordinary numeric-keyboard repeat. Both tests passed.
- `tests/run_client_policy.sh`: exact client matching, bounded kind lists,
  client/kind isolation, allowed-kind precedence, legacy/structured migration,
  actual JSON serialization/parsing, per-kind reset and bounded grants passed.
- Existing parser/writer and relay/session/WiFi recovery host suites passed.
  Normal and synthetic hardware application builds passed.
- `permission_smoke.py` passed against actual relay receipts on the attached board:
  ordinary pairing, current-kind automatic approval with another kind still
  prompting, another client unaffected, per-kind persistence through a real
  reboot, restricted-kind denial, simulated storage failures without signing or
  granting trust, stale-dialog cancellation, and a valid-secret pairing choice
  that enables all kinds and persists across another reboot.
- Webcam images confirm readable pairing, event-review, client-policy and synthetic
  keypad layouts. `live-permissions.jsonl` contains the focused runtime evidence.
  Test-only controls and public synthetic identities are confined to the hardware
  test build and `signer-test` preference namespace.

Reproduce from the repository root:

```sh
tests/run_touch_keypad.sh
tests/run_client_policy.sh
crypto-benchmark/scripts/pio.sh run -c crypto-benchmark/hardware.ini
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  .pio/hardware-build/hardware/firmware.bin
~/.platformio/penv/bin/python crypto-benchmark/scripts/permission_smoke.py \
  --capture-dir .local-validation/approval-captures
```

Restore normal firmware after testing:

```sh
crypto-benchmark/scripts/pio.sh run -c crypto-benchmark/.local/signer.ini
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  .pio/build/esp32-s3-n16r8v/firmware.bin
```

No stored PIN, private key or WiFi password is included in the test logs or images.
No PR, push or overnight test was requested or performed.

## Physical check and installed state

The user physically tested the synthetic keypad and confirmed **one digit per
contact** for individual taps, a hold and separate quick taps. The count-only
serial record rises from 1 through 14 and then decreases to zero during deletion;
no entered digits or stored PIN were recorded. This confirms the reported repeat
problem is fixed in the physical test. Finger-to-digit latency has not been
measured numerically. The keypad remained visible until the user confirmed the
test was complete.

The normal application is installed into the existing app0 slot with no test
controls or synthetic identity override. WiFi credentials, normal signing
identities and the stored PIN are retained. Final image hashes and verification
are recorded in `images.json`; normal runtime status is in `normal-runtime.log`.

The focused live suite also passed with a newline-heavy event body (`live-permissions-long-preview.jsonl`). The final three-action dialog uses a bounded scrollable preview so long text cannot cover the actions; the kind-specific scope is written above the preview. Final layout captures are in `long-preview/`. Confirmation logs include only the dialog title, never its event preview.
