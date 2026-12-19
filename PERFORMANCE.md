# Production crypto performance improvements

The latest keypad and approval-choice update is documented in
[`keypad-approvals-2026-10-30/README.md`](crypto-benchmark/results/keypad-approvals-2026-10-30/README.md).
It adds once-per-contact PIN digit handling, a pairing-time **Approve all events**
choice, and **Always approve** for a particular client's event kind, with
separate persisted per-kind policy and a settings reset control.

These measurements predate the Arduino Nostr v2 migration. The
[30 October update](#signing-nip-44-and-client-permissions--30-october-2026)
describes the last measured signing backend. See the [current worker design](ARCHITECTURE.md#connectivity-modules)
for the v2 client, receive buffers and delivery tracking. New measurements on
the Guition board are needed to compare latency and stack margins.

The signer now reuses ECDH shared secrets for both NIP-44 and NIP-04. NIP-04
uses the installed ESP32 mbedTLS AES implementation. Schnorr still uses the same
uBitcoin signing algorithm and event format.

## Changes

- A shared, fixed-size cache holds eight ECDH results and four parsed private-key
  objects. Entries distinguish local identity and peer; identities use SHA-256
  fingerprints rather than extra persistent private-key hex strings. Keys are
  decoded case-insensitively and validated before use.
- Least-recently-used entries are replaced. Five minutes of inactivity expires
  entries, including across the millisecond clock wrapping. The signer loop
  prunes expired entries. Reloading configuration, changing either signing
  identity, clearing authorized clients, disconnecting, or cleaning up clears
  the cache. Shared secrets are explicitly wiped; uBitcoin wipes private-key
  scalars on destruction. The cache is for the existing synchronous signer task;
  it must be synchronized if crypto is moved to concurrent tasks later.
- Cache misses use the installed uBitcoin library's checked compressed-point
  decoder, replacing GMP reconstruction. Invalid scalars, out-of-field points,
  and off-curve peers are rejected. The higher-level parser was avoided because
  it ignores the decoder's failure return and repeats decompression.
- Event signing reuses the same key objects, avoids duplicate construction on a
  miss, signs the existing binary digest directly, and removes the unused public
  key getter. There is no replacement Schnorr algorithm. The former application
  already reused signing keys, so the fresh-key benchmark saving is not an
  additional gain on every event.
- NIP-04 uses mbedTLS AES-256-CBC (hardware AES is enabled in the installed ESP32
  framework). IVs are copied before the CBC operation. Exact decoded lengths and
  PKCS#7 padding are checked; trailing whitespace and embedded NUL bytes survive
  round trips. Temporary buffers have scoped ownership, removing the old leaks
  and the 100 KB permanently allocated decryption scratch buffer. Encryption
  converts ciphertext directly to Base64, without an intermediate hex round trip.
- Payload/shared-secret trace output and disabled NIP-44 trace construction have
  been removed from the hot crypto path. NIP-44 preserves plaintext whitespace.
  Encryption failures are not signed as empty encrypted responses.

## Validation on the attached ESP32-S3

The offline `regression` target compiles the production crypto sources directly,
uses only public synthetic keys, and disables Arduino NVS initialization. It does
not run the signer UI, networking, preferences, or stored identities.

- **116 checks passed**, including AES NIST known-answer encryption, software-AES
  ciphertext equivalence, exact NIP-04/NIP-44 round trips, malformed input and
  padding rejection, invalid keys, cache identity separation, eviction,
  expiration, timer wraparound, and clearing.
- **12 event signatures** independently verified on the host; event hashes and
  decrypted response contents also checked. Payloads include 32, 256, 1,024 and
  4,096 bytes; AES additionally covers padding boundaries and an empty message.
- After **128 additional 256-byte NIP-04 round trips**, free heap was unchanged:
  362,176 bytes before and after.
- A production NIP-44 encryption smoke measurement at 256 bytes took **106.781 ms
  cold**, then **3.215 ms median** over five cache hits (3.212–3.251 ms). This is
  a smoke check with synthetic keys, not a replacement for the original
  three-boot benchmark or a measurement of total device responsiveness.
- Signer, regression, and preserved baseline firmware builds passed. Six host
  regression tests passed. Signer image: **1,597,856 bytes**, fitting the attached
  board's 2 MiB active application slot.

Raw checks, verification messages, timing samples and heap counts are in
[`crypto-benchmark/results/production-regression.log`](crypto-benchmark/results/production-regression.log).
The original benchmark report remains historical; its source implementation is
frozen in [`crypto-benchmark/baseline/`](crypto-benchmark/baseline/). Its 13 files
were verified byte-for-byte against the recorded pre-integration repository
revision. New build manifests go to `.local/` without overwriting the historical
measurement manifest.

## Reproduce and install

See the [benchmark README](crypto-benchmark/README.md) for pinned dependency
versions, preparation, regression commands, and application-only flashing.
From the repository root, after preparing the installed dependencies:

```sh
crypto-benchmark/scripts/pio.sh run -c crypto-benchmark/.local/signer.ini
crypto-benchmark/scripts/pio.sh run -d crypto-benchmark -e regression
~/.platformio/penv/bin/python -m unittest discover -s crypto-benchmark/tests -v
```

The temporary regression firmware was replaced with the rebuilt original
benchmark after validation. A subsequent signer upload using the corrected root
configuration was interrupted by repeated USB disconnects. **The latest
application write is incomplete; finish the upload before using the device.**
Only the application slot was targeted; partition metadata and settings were
not written. To complete installation while preserving the existing layout:

```sh
pio run --target upload
```

The root project's normal `pio run --target upload` now uses this helper
automatically. Its pinned Espressif32 6.12.0 platform selects Arduino ESP32
2.0.17, avoiding the display library's incompatibility with Arduino 3.3.11.
The helper validates the actual partition table and selected slot before
writing only the application, since this device's installed layout differs
from the board definition.
Running the signer subsequently uses its existing settings normally; regression
validation itself does not access stored keys.

## Application performance: first batch

The next changes address display traffic, redundant status updates, request
logging and JSON allocation. Time synchronization and a dedicated signing worker
remain separate follow-up work; the application still processes requests
synchronously.

- `Display::displayFlush()` copies every LVGL drawing chunk into the existing
  canvas, then transfers the canvas only when `lv_disp_flush_is_last()` is true.
  With the current 320×480 RGB565 display and one-fifth-screen draw buffers, a
  full redraw split into five chunks sends 307,200 pixel bytes rather than
  1,536,000. This is an 80% reduction in that transfer count/volume, **not a
  measured 5× improvement in overall rendering or device responsiveness**.
- WiFi and relay status labels compare their current text and color before
  updating LVGL. Screen cleanup clears the external label references, so a new
  screen gets the correct state without relying on a cached widget address.
- Full decrypted requests, response payloads, fragment contents and event text
  are no longer printed by the signer request handlers. Error and status messages
  remain available.
- The three JSON documents no longer request 2,200,000 bytes of pool capacity at
  startup. They begin empty, grow only when needed, and retain their capacity for
  subsequent requests. The limits below bound document capacity; ciphertext,
  strings and other application allocations are additional. Growth may briefly
  hold both old and new pools.
- The WebSocket callback parses its length-delimited frame once and extracts both
  sender and ciphertext. It no longer constructs two full-frame `String` copies,
  searches arbitrary text for event markers, or reparses the envelope to decrypt
  it. Routing checks the actual `EVENT` array and integer kind 24133.

| Input | Maximum input bytes | Maximum retained JSON pool |
| --- | ---: | ---: |
| Relay envelope | 147,456 (144 KiB) | 196,608 (192 KiB) |
| Decrypted request | 100,000 | 131,072 (128 KiB) |
| Event parameters | 100,000 | 131,072 (128 KiB) |

Maximum retained capacity across the three pools is 448 KiB. A small envelope
uses a 2 KiB pool in the host test. Inputs above the limits, excessively complex
JSON, malformed/concatenated frames and invalid field types are rejected;
failed parses clear the document so an earlier request cannot be reused. The
existing WebSocket transport's own limits still apply. No change is made to the
cryptographic algorithms or client authorization checks.

Validation for this batch:

```sh
tests/run_json_performance.sh
~/.platformio/penv/bin/python -m unittest discover -s crypto-benchmark/tests -v
pio run
crypto-benchmark/scripts/pio.sh run -d crypto-benchmark -e regression
```

The host parser tests run the production parsing code and installed ArduinoJson
with AddressSanitizer and UndefinedBehaviorSanitizer. They cover non-terminated
buffers, lengths up to the full request budget, ordinary benchmark sizes,
capacity reuse, node-heavy growth, malformed input, false event markers, embedded
NULs, trailing junk and stale-state rejection. The seven existing host tests also
pass. Both firmware targets build.

This batch has **not been flashed or measured on-device** following the earlier
USB failures. The 116 on-device checks above belong to the earlier crypto-only
revision. Hardware validation still needs to check screen transitions, touch,
WiFi/relay status changes and signing responses, and measure full/partial redraw
times and heap usage. Do not interpret build or host-test success as that hardware
validation.

## Application performance: second batch

- The synchronous canvas renderer now uses one LVGL draw buffer. At 320×480,
  RGB565 and one-fifth-screen buffering, this removes a 61,440-byte (60 KiB)
  internal RAM allocation. This is a calculation from the allocation size, not
  an on-device free-heap measurement. Canvas storage and buffer size are unchanged.
- Removed four unused queues and the obsolete status timer from `main.cpp`.
  WiFiManager retains its active queues, task and connection monitoring. Also
  removed the unused WiFiManager NTP client and its UDP socket, and the two
  unnecessary 1 ms delays inside WiFi UI timer callbacks. The main loop still
  yields to the scheduler.
- Replaced synchronous NTPClient updates with ESP32 SNTP, started once after
  WiFi connects and stopped at signer cleanup. Its network replies and retries
  run outside the UI loop. The removed NTPClient wait could spend approximately
  one second polling for a missing reply. SNTP is configured for a 60-second
  synchronization interval; the system clock continues between synchronizations.
- Response events and UI timestamps now read the system clock directly, removing
  the previous up-to-30-second timestamp staleness. Before the clock has a usable
  epoch (2020 or later), incoming signing requests are rejected with a retry
  message instead of generating relay events with an invalid timestamp. They are
  not queued: clients must retry after time synchronization. No key, authorization
  or signing algorithm changes are included in this batch.

Validation: the signer builds; the production JSON parser tests pass under
AddressSanitizer/UndefinedBehaviorSanitizer, and all seven existing host tests
pass. These tests do not exercise SNTP or the physical display. Hardware checks
still needed: cold boot with working and unavailable NTP, WiFi reconnect, correct
advancing event timestamps, full/partial redraws, touch, and free internal heap.
This batch has not been flashed following the earlier interrupted USB upload.

Signing operations and WebSocket/TLS connection establishment still run on the
application task and can stall the UI. Moving them requires explicit ownership
of the shared crypto cache and request state, bounded queues, cancellation on
identity/authorization changes, and delivery of UI updates on the main task.
That worker-task refactor is deferred; this batch makes no claim to eliminate
all pauses or to provide a measured overall responsiveness gain.

## WebSocket reliability

The application now owns reconnection. `RelaySocket` separates one explicit
TCP/TLS attempt from polling an existing connection; polling cannot enter the
library's automatic reconnect path. Disconnect/error callbacks request recovery,
which closes the transport after the receive callback has returned. Each failure
schedules one retry after 5, 10, 20, 40, 80, then at most 160 seconds. Retries
continue without restarting the device. An explicit disconnect stops retries;
repeated connection notifications do not reset backoff. Pausing background work
closes the active session and resumes through the retry controller. Connection
attempts have a 30-second application deadline, checked when control returns to
the main loop; it does not preempt a blocking TCP/TLS call.

Heartbeat pings contain a random four-byte token. Only a matching pong clears the
outstanding ping, with a 15-second deadline. Pings are sent at five-second
intervals when no pong is outstanding. Event traffic and server pings cannot mask
a missing pong. All elapsed-time checks in the controller handle `millis()`
rollover. Subscription send failures and `CLOSED` for the signer subscription
request recovery. Relay URL changes close the previous session first.

Every response checks its send result and tracks the outgoing event ID in a
bounded eight-entry acknowledgement ledger. A matching Nostr `OK` with a boolean
result records acceptance or rejection. Unknown, duplicate and malformed
acknowledgements are ignored. A rejection is shown as a failure; a send failure,
30-second acknowledgement timeout or disconnect is reported as **delivery
unknown**. No response or signing request is automatically replayed. A relay's
positive acknowledgement confirms relay acceptance, not receipt by the remote
client. Local signed-event history remains a record of signing; connect success
is shown only after positive relay acknowledgement. When the ledger is full,
new requests are rejected with a retry message before cryptographic work.

Fragmented text messages are assembled up to 144 KiB, with a 30-second total
assembly deadline. Overlapping starts, orphan continuations, oversize messages,
allocation failure, binary messages and expired assemblies trigger recovery.
Ping/pong frames can interleave with text fragments. Partial data is freed on
completion or session reset. Buffer growth can temporarily hold both old and new
allocations. Authorization dialogs carry a session generation so approval after a
reconnect cannot send a response belonging to the old session.

Validation:

```sh
tests/run_relay_reliability.sh
tests/run_json_performance.sh
~/.platformio/penv/bin/python -m unittest discover -s crypto-benchmark/tests -v
pio run
```

All pass. The new tests exercise the production recovery state, fragment buffer,
acknowledgement parser and ledger under AddressSanitizer/UndefinedBehaviorSanitizer,
including rollover, repeated failures, unmatched pong tokens, capacity exhaustion,
fragment cleanup, and IDs extracted from a 90,000-byte ciphertext response. An
instrumented WebSocket boundary checks that the production socket adapter never
starts a connection from its polling method. This is not an integration test of
real WiFi/TLS, relay callbacks or LVGL.

Not flashed or validated on hardware. Before deployment, exercise a relay that
withholds/mismatches pongs, accepts/rejects/ignores responses, sends fragmented
frames, and closes subscriptions. Also test WiFi loss/recovery, intentional
disconnect, pausing/resuming background work and stale authorization dialogs.
Confirm bounded heap use during repeated reconnects and maximum-size fragments.
The worker-task refactor and task-progress watchdog remain deferred: synchronous
TLS and signing can still delay the UI, so this is a recovery improvement rather
than a claim of fully nonblocking operation.

## Bounded UI work and asynchronous signing/relay workers

This batch implements the worker refactor and partial screen transfers previously
listed as deferred. Earlier on-device timing and signature results above do not
validate this revision.

- Signed-event history retains the latest **20** entries (kind and timestamp
  only). Content is no longer retained. The vector is reserved once; adding an
  event deletes at most the oldest visible row and inserts one new row. Screen
  creation reconstructs at most 20 rows. The initial choice of 50 was reduced
  because LVGL uses a 32 KiB pool shared with all widgets and dialogs.
- Each LVGL RGB565 rectangle is sent to the panel's address window. The canvas is
  kept consistent, but is not flushed in full for each refresh. The configured
  zero rotation is enforced at compile time. Pixel transfer volume is now twice
  the rectangle area in bytes; this is a calculated transfer reduction, not a
  measured frame-rate claim. Full-screen refreshes still transfer all pixels.
- NIP-44 wrappers accept large inputs by reference, avoid copying ciphertext
  unless trimming is needed, allocate the final payload at its exact size, and
  no longer format a MAC trace that was never displayed. Shared-secret and
  signing cache ownership belongs exclusively to the crypto worker.
- Event JSON uses linked string values and preallocated output instead of
  repeated in-place escaping. Content is not modified while signing. JSON quoting
  handles backslashes, quotes and control characters; RPC results and IDs also
  use proper JSON serialization. No Schnorr algorithm or Nostr message format was
  replaced. Previously malformed escaping is corrected.
- AP startup schedules its one-second transition instead of sleeping in the UI
  callback. Duplicate starts are ignored, a pending start can be cancelled, scan
  storage is released after copying results, and the WiFi worker no longer waits
  an extra 100 ms after every command.
- Reconnect backoff resets only after a connection lasts at least 60 seconds.
  Brief connections no longer keep a flapping relay at the minimum retry delay.

The relay worker owns the WebSocket object, transport attempts, fragment buffer,
heartbeat, acknowledgement ledger and relay-envelope JSON document. The crypto
worker owns all request decryption, signing, encryption and crypto-cache access.
Both run on core 0 at priority 1; the existing Arduino/LVGL loop remains on its
configured task. The workers never call LVGL, UI, Display, preferences or client
approval callbacks. Main-task code checks authorization, parses decrypted RPC
parameters, controls dialogs and processes results without waiting for workers.

Queues and ownership:

| Path | Limit | Ownership |
| --- | --- | --- |
| Relay → main | 4 events | Transferred heap objects; overflow is reported |
| Main → relay | 2 encrypted responses | Moved payload; max 144 KiB per response |
| Crypto request/result | 1 total outstanding job | Admission stays occupied until result consumption |
| Relay acknowledgements | 8 IDs | Relay worker only |
| Fragment buffer | 144 KiB | Relay worker only; bounded growth |

The relay and crypto task stacks reserve 12 KiB and 16 KiB respectively, plus
queue/control overhead. Request snapshots carry key material only to the crypto
worker; private-key snapshots are wiped before result publication and again on
object destruction. Remaining private-key serial debug statements were removed.
Cancellation changes session generations rather than deleting tasks during TLS
or crypto operations. Tasks are lifetime services; signer cleanup stops relay
work and requests cache invalidation. A bounded in-flight operation can finish,
but stale results cannot be queued under a new session. A transport write already
in progress cannot be recalled.

Session generations survive every decrypt/authorize/sign/send stage. Identity
changes, revocation and disconnect invalidate old work; authorization is checked
again before queueing a crypto result. Command revisions separately prevent a
late TLS callback from reactivating a stopped or replaced connection. Queue
saturation asks the client to retry; requests are not silently replayed. Connection
status widgets update only when connection intent/state changes.

Validation completed:

```sh
tests/run_relay_reliability.sh
tests/run_json_performance.sh
~/.platformio/penv/bin/python -m unittest discover -s crypto-benchmark/tests -v
pio run
crypto-benchmark/scripts/pio.sh run -d crypto-benchmark -e regression
```

Host checks pass under AddressSanitizer/UndefinedBehaviorSanitizer, including
concurrent single-job admission, stale connection callbacks, session invalidation,
flapping-backoff reset and rollover, JSON control characters/embedded NULs and
100,000-byte linked content. Both firmware targets build. The device regression
suite now also includes escaped-content signature verification, exact decoded
content and unchanged signing input; those added device checks are compiled but
have **not** been run on hardware.

Not flashed following the earlier interrupted USB upload. Hardware validation
still needs screen colors/regions/full redraws, repeated signing with the history
at its cap, touch during slow TLS, queue saturation, AP start/cancel, reconnects
and identity/revocation changes during in-flight work. Record free internal heap,
worker stack high-water marks and UI latency during those runs. Main-task RPC
parsing, configuration/key derivation and AP web-server handling can still take
time; this change does not claim that every application path is nonblocking.
A task-progress watchdog remains a separate follow-up after observing these
worker timings; no aggressive reboot watchdog was added.

## Display regression correction

The user reported corrupted home-screen output after the partial-transfer change,
with a photograph showing displaced and garbled text. Direct rectangle transfers
have been removed. `displayFlush()` again composes LVGL rectangles in the canvas
and sends the complete canvas only on the last flush of each refresh. This
supersedes the partial-screen-transfer claim above. The single LVGL buffer,
bounded history and worker changes remain in place.

The signer rebuild passes. The correction still needs a device upload and visual
confirmation; the photograph identifies a regression but does not establish its
precise panel/driver cause.

## Overnight WiFi/relay recovery correction

The overnight log showed an active application with WiFi and relay both offline.
It did not include a disconnect reason, so the original radio/link failure is
not established. Inspection found no application WiFi retry policy beyond the
framework's reason-dependent automatic reconnect. The WiFi UI's 15-second
connection timeout also turned the radio off. Both could leave recovery dependent
on another UI action.

WiFi now has a main-task retry policy that submits connection work to the existing
WiFi task using credentials already held in RAM. It allows 30 seconds for ordinary
framework recovery, then retries with intervals of 60 and at most 120 seconds,
without exhausting a retry count or rebooting. Each attempt restores station
mode, resets association without erasing credentials, and enables auto-reconnect.
A queued recovery attempt is skipped if WiFi already recovered. Command revisions
reject obsolete queued connect/disconnect operations. AP operation, active scans
and paused settings suspend recovery; an intentional disconnect disables it.
The UI timeout reports failure without disabling the radio. Actual disconnect
reason/status numbers and scheduled retries are logged, without passwords.

Temporary WiFi loss now pauses relay availability while retaining connection
intent. Explicit signer shutdown still stops retries. A separate availability
revision records brief down/up transitions even if both occur during a blocked
TLS/socket operation: the relay worker closes the old session and returns to its
retry controller instead of remaining internally connected with a cleared public
connection flag. Old crypto results remain invalidated by session generation.

Validation: the firmware builds, and the host recovery suite passes under
AddressSanitizer/UndefinedBehaviorSanitizer. New cases simulate a full day of
WiFi retry scheduling, restoration, bounded backoff, queued work, paused and
explicitly stopped recovery, clock rollover, and a brief network loss during
relay work. These are deterministic state tests, not an actual overnight run.
This correction is not flashed here. Verify on hardware by removing/restoring
the access point, then run another overnight soak and retain the new WiFi reason
and retry messages if a drop occurs.

## Signing, NIP-44 and client permissions — 30 October 2026

Implemented on `codex/nip44-signing-improvements`, starting at `7068d15`.
This builds on the existing crypto/relay workers, cache, reconnect controller,
fragment handling and display changes described above; those are not new gains.

- Bitcoin Core libsecp256k1 **v0.7.1**, pinned and vendored with its MIT license,
  now signs event and transport digests. The ESP32 build uses 32-bit arithmetic,
  an 11/6 signing comb and a small verification window. Context blinding and
  BIP-340 auxiliary input use ESP32 randomness. Private keypair/auxiliary buffers
  are wiped after use; the persistent context retains blinding state, not keys.
  Existing uBitcoin ECDH and NIP-04 cipher behavior remain in use.
- NIP-44 caches the extracted conversation key alongside each existing bounded
  shared-secret entry; the same expiry/invalidation wipes it. Message keys use
  HKDF-Expand. The previous full HKDF on raw ECDH was equivalent, not a standards
  defect. Remaining ChaCha20 trace construction is removed; nonce generation
  uses the ESP32 random-fill API, and MAC comparison avoids early exits.
- Relay events preserve their complete signed fields. The crypto task verifies
  strict NIP-01 field types, recipient tags, canonical event hash and BIP-340
  signature **before decryption**. Requests more than five minutes old or one
  minute in the future are rejected. A bounded, per-session filter rejects the
  last 32 authenticated event IDs; it is not an unlimited replay ledger or an
  exactly-once execution guarantee.
- The main task retains up to four later requests and 192 KiB of their serialized
  events while a request is decrypting, signing or awaiting approval. The relay's
  existing four-item incoming queue and two-item outgoing queue remain bounded
  separately. Only one crypto stage is outstanding; completion-to-next-stage
  transitions have priority over later requests. Approvals expire after 60 s;
  queued requests expire after 120 s. Overload/queue expiry reports a local error
  and closes the relay session for recovery instead of silently consuming busy
  requests. Callers still need request timeouts and retries; disconnects cannot
  guarantee delivery. Valid requests receive explicit denials for authorization,
  kind restrictions, rejected approvals and supported crypto-operation failures.
- Exact client identifiers replace substring membership. Structured preferences
  migrate exact legacy pipe-delimited entries with automatic signing retained.
  New clients start with approval for every `sign_event`, including clients
  connected with the pairing secret. At the 30-client limit, new authorization
  fails instead of silently evicting another app. Settings → Authorized Clients
  uses the existing PIN check and provides automatic-signing control, up to 32
  comma-separated allowed kinds (empty means all), and individual revocation.
- Each pending approval owns its request, identity/session/permission revisions
  and callback token. Permission/key/session changes cancel stale approvals,
  queued work and results. Confirmation callbacks are freed when their overlay
  is deleted, including screen changes. All LVGL operations remain on the main
  task. Approval keeps the display awake until answered or expired. Event content
  is explicitly a bounded preview, not a full event inspection interface.
- Station connections disable WiFi modem sleep for the USB-powered use case.
  No latency gain is claimed for that setting without network measurements.

Fresh on-board measurements, precise boundaries, raw before/after samples, memory,
backend selection and fixture provenance are in
[`crypto-benchmark/results/signing-2026-10-30/README.md`](crypto-benchmark/results/signing-2026-10-30/README.md).
Warm median signing was **55.192 → 11.460 ms**. The comparable offline 256-byte
crypto sequence was **159.913 → 30.017 ms median**, **159.992 → 30.034 ms p95**;
cache-cleared first calls were **223.542 → 134.322 ms**. These are not measured
network request or touch-response latencies. The expanded board regression passed
**437 checks and 55 independently verified signatures**. Host policy/migration,
parser/writer, relay lifecycle, WiFi recovery simulation and seven existing Python
checks passed. Hardware runtime networking and simultaneous-request/approval
integration also passed the short live smoke run described below.

### Reproduce the new validation

```sh
tests/run_client_policy.sh
tests/run_json_performance.sh
tests/run_relay_reliability.sh
~/.platformio/penv/bin/python -m unittest discover -s crypto-benchmark/tests -v
crypto-benchmark/scripts/pio.sh run -d crypto-benchmark -e regression
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  crypto-benchmark/.pio/build/regression/firmware.bin
~/.platformio/penv/bin/python crypto-benchmark/scripts/regression.py \
  --output .local-validation/regression.log
```

`crypto-benchmark/hardware.ini` is a separate, opt-in application test image. It
uses public synthetic user/device/client scalars 1/2/3 and the `signer-test`
preference namespace, while using the board's ordinary WiFi setup. Its serial
controls are compiled out of the normal firmware. It has isolated build and
library-link directories so switching configurations does not remove an image
being uploaded. Build and run the short test only after configuring WiFi:

```sh
crypto-benchmark/scripts/pio.sh run -c crypto-benchmark/hardware.ini
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  .pio/hardware-build/hardware/firmware.bin
~/.platformio/penv/bin/python crypto-benchmark/scripts/relay_smoke.py
```

The client checks actual decrypted response receipt and independently verifies
both event signatures; an OK from the relay is insufficient. It exercises
individual requests, four overlapping requests, kind denial, approval/denial,
overlapping approvals, revocation during approval and recovery after a five-second
WiFi disconnect/reconnect outage. It is short and does not schedule or run overnight work.
Restore the normal application after any synthetic test:

```sh
crypto-benchmark/scripts/pio.sh run -c crypto-benchmark/.local/signer.ini
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  .pio/build/esp32-s3-n16r8v/firmware.bin
```

### Remaining validation and follow-up

After WiFi was provisioned with the user-supplied network, actual client receipts,
four overlapping requests, kind rejection, approvals/denials, overlapping approval
ownership, revocation during approval, and a five-second WiFi disconnect/reconnect
passed the live smoke test. The first restored signing response arrived after
7.768 seconds of recovery, with a 582.879 ms request round trip. The WiFi setup is
retained on the board; no password is included in sources, logs or this report.

Fresh live before/after timings on the same WiFi, relay and synthetic identities
were 630.016 → 604.289 ms warm median, 1288.482 → 1015.876 ms p95, and
816.358 → 691.212 ms for the first request. Each run has 20 warm requests and one
first request, on a separate boot. Incoming authentication is included in the
implementation run. These sequential public-relay samples are noisy and show
only a roughly 4% median reduction; the offline crypto improvement does not
translate directly into a network-wide speedup. The recorded main-loop maximum
during individual signing was 62 ms before and 61 ms after. During control changes
and display transitions, the implementation recorded up to 177 ms; during the
radio outage it continued at approximately 6–7 ms between loop iterations.
These instrumented loop gaps include UI/serial work and are not physical touch
latency. Physical touch accuracy and peak internal/PSRAM/worker-stack usage under
maximum payloads still need measurement. A later soak can investigate long-term
heap behavior and network churn; none has been started or scheduled. Full event
inspection and a larger, durable replay/deduplication policy are useful follow-ups.

### Final installed board state

The normal signer application was written and verified at `app0`, offset
`0x10000`, using the existing 2 MiB application slot. Image size: **1,678,960
bytes**; SHA-256:
`26356594788ccc0be02f1cfffdce760248fc6c0da0004550e1384b76fa69cb4e`.
Static RAM reported by the linker is 93,392 bytes. Boot, display/touch-controller
initialization, WiFi connection and relay connection were confirmed; the final
webcam frame shows the connected status screen. Synthetic identities and serial
test controls are not active in this normal image. The board has **no configured
user signing identity**; import the intended key through the existing PIN-protected
local setup flow before using it for that identity. No existing signing key was
replaced with a public test key. The source changes remain on the implementation
branch; no push, PR or overnight automation was created.

## Keypad and persistent approval choices — follow-up

The touch driver now retains contact state through interrupt gaps, recognizes
finger-count/lift reports and rejects incomplete I2C reads. PIN digits alone
suppress long-press repetition; backspace and ordinary keyboard repeats remain.
Real-LVGL/production-driver host tests cover immediate insertion, a held contact,
periodic report IRQs and fast separate taps. The original driver reproduces the
false-release failure under the same held-contact test.

Pairing offers **Pair (ask each time)**, **Approve all events**, and **Reject**,
including for a valid bunker secret. Individual review offers **Approve**,
**Always approve**, and **Reject**. Per-kind trust is separate from allowed kinds
and global automatic approval, and is visible/editable/resettable in client
settings. Persistent choices are saved before proceeding; failure grants no
trust and signs nothing. Existing client policy migrates without broadening
approval rules. The prior crypto/NIP-04 sources are unchanged.

Focused live relay tests on synthetic identities passed client/kind isolation,
restriction precedence, per-kind and global-choice reboot persistence, stale
approval cancellation and storage-failure behavior. Webcam captures show the
new layouts. The user physically tested a tap, a hold and separate quick taps
and confirmed one digit per contact; only digit counts were recorded. Quantitative
finger-to-digit latency remains unmeasured. Updated normal firmware is
installed; existing normal keys, PIN and WiFi settings are preserved. The
[follow-up report](crypto-benchmark/results/keypad-approvals-2026-10-30/README.md)
contains evidence and the installed image hash in its companion `images.json`.
