# Signing implementation validation — 30 October 2026

Starting revision: `7068d156c6cd32bb591ee6574dd8c936e26d446e` (`feat/performance`).
Implementation branch: `codex/nip44-signing-improvements`.

`before.log` is a fresh run of production crypto at the starting revision, using
only synthetic scalars 1 and 2. `after.log` is the expanded production regression
run. Historical benchmark files elsewhere in `results/` have not been replaced.
`summary.csv` uses the nearest-rank p95 and excludes iteration 0 from warm samples.

| Case | Before first / warm median / warm p95 (ms) | After first / warm median / warm p95 (ms) |
| --- | --- | --- |
| NIP-44 encryption, 256 bytes | 106.647 / 3.121 / 3.129 | 105.406 / 1.653 / 1.687 |
| Offline crypto sequence, 256 bytes | 223.542 / 159.913 / 159.992 | 134.322 / 30.017 / 30.034 |

The offline sequence decrypts a prepared 256-byte NIP-44 payload, signs it as an
event, then encrypts and signs the event as a response. It **does not include**
NIP-46 JSON request parsing, incoming event authentication, worker handoffs,
network, TLS, UI, client receipt, or confirmation time. This is a reproducible
crypto comparison, not a full application request benchmark. Twenty warm samples
and one cache-cleared first sample per version; the encryption-only smoke has
five warm samples. One boot per version. The baseline has approximately 120 and
160 ms timing bands, so the raw samples matter; these are short engineering
measurements, not a multi-boot statistical study.

Both backends were also measured in the same firmware on the same 21 changing
message digests, with cached uBitcoin keys and fresh libsecp256k1 keypair objects:

| Backend | First ms | Warm median ms | Warm p95 ms |
| --- | ---: | ---: | ---: |
| uBitcoin `877542f` | 113.596 | 55.192 | 95.185 |
| Bitcoin Core libsecp256k1 v0.7.1 | 12.095 | 11.460 | 11.462 |

The first backend sample clears application key caches; the libsecp256k1 context
has already been initialized by event regression tests. Its value must not be
presented as a first-ever context initialization measurement. The production
backend choice is libsecp256k1: approximately 4.8× faster warm median signing in
this test, lower observed variance, all independent signature checks passed.
ECDH remains on the existing checked uBitcoin path. NIP-04 cipher behavior is
preserved; its 128-round-trip heap check remains unchanged before/after within
each run (362,176 bytes baseline and 361,880 bytes after).

Warm offline-sequence free heap before each operation was 362,080 bytes before
and 361,588 bytes after; while retaining the response it was 359,776 and 359,284
bytes respectively. That is 492 bytes less free heap in this harness. This is
not peak memory or a full application heap measurement. It includes the
conversation-key fields and backend context, and no display or networking.

The after suite passed **437 checks with 55 host-verified signatures**, including
all official NIP-44 conversation/message-key, padding, short/long ciphertext and
invalid-key/decryption fixtures; all published BIP-340 verification fixtures; four
exact BIP-340 signing fixtures; malformed/altered/wrong-recipient/future/stale
incoming event rejection; and existing NIP-04/cache/serialization regression.
The host independently checks the two backends using python-ecdsa arithmetic.

The real-relay smoke runner uses a separately implemented Python NIP-44 client
(cryptography ChaCha20, Python HKDF/HMAC, python-ecdsa BIP-340 signing), checked
against an official ciphertext fixture. It verifies both response-event and
signed-event hashes/signatures and decrypts actual client receipts; relay OK
messages are never counted as client receipt.

## Real relay and UI

WiFi was configured with the user's supplied network after the initial offline
checks. No password is included in this folder, sources or reports. The temporary
local credential file was deleted; the board retains ordinary WiFi preferences.

The live comparison uses a temporary copy of the starting application and the
implementation application, with identical synthetic user/device/client scalars
1/2/3, the same WiFi network and `relay.nostrconnect.com`. Each run starts on a
fresh boot, with one first request and 20 warm individual 256-byte-content
`sign_event` requests. All response and signed-event hashes/signatures and the
returned event fields are independently checked on the host. Timing starts just
before sending the prepared client event and stops when the response event is
received, before host signature validation. No relay acknowledgement is counted
as client receipt. See `live-before.jsonl`, `live-after.jsonl`, and `live-summary.csv`.

| Client receipt round trip | Starting application | Implementation |
| --- | ---: | ---: |
| First request | 816.358 ms | 691.212 ms |
| Warm median (20) | 630.016 ms | 604.289 ms |
| Warm p95 (nearest rank) | 1288.482 ms | 1015.876 ms |

The sequential public-relay samples have substantial network jitter. The observed
median improvement is approximately 4%, despite the much larger offline crypto
saving. The implementation adds incoming authentication; the starting application
does not authenticate these events. The temporary baseline modifies only fixture
configuration/namespace and loop instrumentation; its patch is saved alongside
this report. A later repeated-boot, interleaved measurement would better separate
network variation from firmware effects.

The live smoke passed four concurrent request receipts, kind restriction,
approve/deny, overlapping approvals, revocation of a pending approval and recovery
from a real five-second WiFi disconnect. Recovery was observed after 7.768 s and
the next request completed in 582.879 ms. The final complete smoke (`live-final.jsonl`) and separate control checks also passed
cancellation after signing-key and relay-session changes. Cancellation checks
explicitly reject any later successful result for a cancelled request ID. The
overload check fills the queue while an approval is pending, observes the local
error and disconnected session, then checks recovery and a fresh ping. Rapidly
repeating injected outages exercises the pre-existing exponential backoff, so the
smoke runner allows up to 210 s for reconnect; an earlier 45 s recovery probe was
insufficient after repeated failures. These are bounded short checks, not a soak.

During the 21 individual requests, instrumented main-loop maximum gaps were 62 ms
before and 61 ms after; setup/control/display transitions reached 177 ms in the
implementation run. During the WiFi outage, loop gaps were approximately 6–7 ms.
This does not establish physical touch latency. Full-application free heap was
89,444 → 83,352 bytes across the baseline individual-request series, and
87,016 → 80,480 bytes in the implementation series (exact samples in the logs).
These figures include live TLS/network/UI state, not just crypto, and are not peak
memory or evidence of a sustained leak. Worker stack high-water marks and maximum
payload memory still need measurement.

Webcam review confirmed readable client-list, policy-editor and confirmation
layouts (`client-list.jpg`, `client-details.jpg`, `approval.jpg`). Both confirmation
button callbacks were exercised through test-only LVGL events. The touch controller
initialized successfully; physical touch accuracy/latency was not measured.

The final complete smoke also repeats the 21-request timing series; the primary comparison above retains the first implementation run rather than selecting the faster of repeated runs. A final enlarged-authentication regression is saved as `final-regression.log`. No overnight test was run or scheduled.

## Final installed image

Normal application: **1,678,960 bytes**, static RAM 93,392 bytes. The uploader
verified its write into the existing 2 MiB `app0` slot at `0x10000`; partition
metadata, bootloader and other slots were not written. Image SHA-256 is
`26356594788ccc0be02f1cfffdce760248fc6c0da0004550e1384b76fa69cb4e`.
`manifest.json` records source/image hashes and pinned versions. `final-boot.log`
and `final-board.jpg` confirm normal application boot, display/touch-controller
initialization and WiFi/relay connection. Test-only serial controls were checked
absent from this binary. The user signing identity is not configured in normal
preferences; it is ready for the intended key to be imported through local setup.
The public synthetic fixtures were not installed as the normal signing identity.
