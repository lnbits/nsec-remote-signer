# Production crypto performance improvements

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
