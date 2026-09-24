# ESP32-S3 crypto benchmark

An isolated firmware target for the Guition JC3248W535. It compiles the signer's
pre-optimization crypto sources preserved in `baseline/` directly, without its UI, display,
WiFi, relay, Preferences, or settings modules. The `regression` target instead compiles the current production crypto directly. Arduino's automatic NVS initialization is
linker-wrapped out, including its erase-on-initialization-error recovery path.
This prevents the benchmark startup from initializing or repairing key/settings storage.

See **[RESULTS.md](RESULTS.md)** for measured results and recommendations.

## Build

Run these commands from the repository root. Python examples use this computer's
PlatformIO Python environment; another environment needs `scripts/requirements.txt`.

```sh
python3 crypto-benchmark/scripts/prepare.py
crypto-benchmark/scripts/pio.sh run -d crypto-benchmark
```

The local key fixture is `crypto-benchmark/include/local_keys.h`, ignored by Git.
The supplied benchmark pair has been installed there locally with owner-only
permissions. On another checkout, copy `local_keys.example.h` to `local_keys.h`
and fill in a test pair. Firmware checks that the public key matches the private
key before measuring anything. A synthetic scalar-2 peer is used for exchanges.
Do not commit the fixture or firmware binaries, which contain the test key.

The preparation helper uses an isolated PlatformIO core under
`/private/tmp/crypto-benchmark-pio` and reuses installed packages. It requires:

- PlatformIO Espressif32 **6.12.0**;
- Arduino ESP32 **2.0.17**, package `3.20017.241212+sha.dcc1105b`;
- Xtensa ESP32-S3 GCC **8.4.0+2021r2-patch5**;
- uBitcoin commit **877542fdc16319dd92a7d2a679ea9dacce474bd2**;
- ArduinoJson **6.21.5**, gmp-ino **0.1.0**.

Library paths point to this repository's already-resolved signer dependencies in
`.pio/libdeps/esp32-s3-n16r8v`. The uBitcoin checkout is the Git dependency used in
the signer's linker map, not the similarly named registry copy. `prepare.py`
refuses a different commit. For a clean machine, install the pinned platform and
resolve the signer dependencies using the pinned Git revision instead of moving
`master`, then adjust only the dependency location if PlatformIO assigns a different
cache directory name. Do not silently substitute a newer library for a baseline.

`BENCH_PIO_CORE`, `PIO_BIN`, and `PIO_INSTALLED_CORE` override local tool locations.
`results/build-manifest.json` preserves the original measurement manifest. New builds
record source/dependency hashes and build versions in `.local/build-manifest.json`.

## Flash without replacing the partition table

The connected device's actual partitions differ from the board's default build
layout. **Do not use the benchmark project's default PlatformIO upload**: it
would also write a partition table and boot metadata. The root signer project's
Upload command is now configured to use the application-only helper automatically.

```sh
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  crypto-benchmark/.pio/build/benchmark/firmware.bin \
  --port /dev/cu.usbmodem1101
```

This helper reads only the partition table and OTA boot-selection metadata,
validates their checksums and checks the selected application's capacity, then writes only that app slot. It
never reads key storage, erases the whole flash, or writes NVS, filesystems,
bootloader, partition table, or OTA selection. On the measured device, the active
slot was `app0` at `0x10000`, with a 2 MiB capacity. The firmware fits that slot.
The screen is unused while the benchmark runs; control and results use USB serial.

## Run and summarize

```sh
# Optional short validation: first call, five warmups, one measured sample.
~/.platformio/penv/bin/python crypto-benchmark/scripts/capture.py \
  --smoke --boots 1 --output crypto-benchmark/.local/validation

# Full run: three fresh boots, 100 measured samples per case per boot.
~/.platformio/penv/bin/python crypto-benchmark/scripts/capture.py \
  --boots 3 --output crypto-benchmark/results

python3 crypto-benchmark/scripts/summarize.py crypto-benchmark/results
```

A full three-boot run takes approximately 30–40 minutes on this board. Keep the
capture process connected: it independently verifies every generated signature
and acknowledges the result. That verification and USB traffic occur **outside**
the timed intervals. The separate `schnorr_verify` case measures verification on
the ESP32 itself. `capture.py` resets the device before the first suite and between
suites. Use a different output directory to retain earlier measurements.

Firmware commands are `G` (full suite), `T` (short suite), and `R` (reboot while
idle). Running manually without the host verifier produces failed validations;
use the capture script. Results include failed cases so bugs remain visible.
The capture script rejects duplicate or missing sample records; repeat a pass if
USB transport loses a record. Never estimate missing timings.

## What is measured

There are 67 cases per boot, including scalar operations and 32, 256, 1,024, and
4,096-byte ASCII payloads:

- software AES-256-CBC versus ESP32 mbedTLS AES, encrypt and decrypt;
- public-key construction versus its cached getter, GMP point reconstruction,
  compressed-point parsing, ECDH, and complete shared-secret generation;
- Schnorr signing with a freshly constructed or reused key, and verification;
- NIP-04 and NIP-44 encryption/decryption, with NIP-44 shared-secret reuse;
- event serialization/signing with the existing helper and a benchmark-only helper
  that reuses the key and omits the redundant public-key getter;
- an offline NIP-46-style sequence that parses an encrypted `sign_event` request,
  signs its event, and encrypts/signs the response. The alternative reuses the
  shared secret and benchmark event helper;
- a 256-byte event logging comparison using equal-length redacted placeholders.

Each case has one separately identified first call (`iteration=-6`), five warmups
(`-5..-1`), and 100 samples (`0..99`). Application-level Nostr caches are cleared
before every case. "First call" means first after this cache reset, not a CPU or
instruction-cache flush. Normal steady-state cache behavior remains inside cases. The cached-secret
alternative passes a precomputed secret directly; production cache lookup and
invalidation overhead are not included.

The AES primitive includes key scheduling and IV initialization; copying fixture
buffers is outside the timed section. Encryption/decryption wrapper timings
include their ordinary allocations and encoding. Key fixtures and input payloads
are prepared outside timing. CPU frequency is 240 MHz; WiFi and display are off.

## Correctness and instrumentation

- AES-256-CBC checks a NIST SP 800-38A known-answer block, decrypts it, and checks
  software/mbedTLS agreement for every payload. Hardware acceleration is reported
  only because the compiled SDK defines `CONFIG_MBEDTLS_HARDWARE_AES`.
- Shared-secret alternatives must match the baseline and the reverse exchange.
- Every generated event's canonical hash is checked on-device. Every generated
  signature is checked by an independent BIP340-equation verifier using
  `python-ecdsa` point arithmetic on the host. Its positive fixture comes from the
  pinned uBitcoin test suite; altered messages/signatures/keys are rejected.
- Encryption cases require exact plaintext round trips. Requests must decrypt to
  the exact signed response. This is equivalence/correctness checking for the
  existing implementation, not full NIP protocol conformance certification.
- The frozen baseline NIP-04 functions leak two explicitly allocated temporary buffers per
  encryption. A benchmark-only wrapper records those allocations and frees them
  **after timing and validation**, preventing repeated tests from exhausting RAM.
  Recording allocations adds small harness overhead. Production behavior is not
  patched. Heap columns are sampled before cleanup; this adjustment is essential
  when interpreting them.
- Baseline logging is intercepted only in its benchmark translation unit. String
  construction still occurs, but sensitive content is never emitted. The logging
  comparison transmits equal-length dots and flushes USB before ending the timer;
  it measures this redacted USB logging treatment, not exact production logging
  latency. The shim writes dots individually rather than the production bulk
  string write, so its timing must not be used as a production logging estimate.
- The supplied private key and derived secrets are never emitted. Signature
  verification records contain only the public key, digest, and signature.

The alternative event helper is deliberately restricted to the safe ASCII fixtures
and fixed kind/timestamp/tags in this experiment. It is **not** a replacement for
production JSON serialization. The signer algorithm, nonce algorithm, and protocol
wire format are not changed. Results apply to these inputs and this build; UI,
relay, WiFi, confirmation delays, and broader message/signature distributions are
outside the experiment.

## Output files

- `samples.csv`: every first call, warmup, and measured interval, including validity
  and free heap before/after each operation.
- `summary.csv`: per-boot medians, p95, min/max, operations/s, bytes/s, and heap.
  An entire boot/case is marked `INVALID` if any operation fails or samples are
  missing. Invalid cases have blank aggregate performance fields; first-call and heap
  observations remain available as diagnostics.
- `serial.log`: original serial records, including public signature checks.
- `device.json`: runtime versions, CPU/PSRAM/heap, image size, and failure counts.
- `build-manifest.json`, build logs, and `device-partitions.bin`: reproducibility
  evidence; the partition-table file contains no stored settings or key contents.

## Restore the signer application

The benchmark is intentionally left installed after measurement. To restore the
unchanged signer without altering the existing partition table:

```sh
python3 crypto-benchmark/scripts/prepare.py
crypto-benchmark/scripts/pio.sh run -d . -c crypto-benchmark/.local/signer.ini
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  .pio/build/esp32-s3-n16r8v/firmware.bin --port /dev/cu.usbmodem1101
```

The isolated override pins the platform used for both builds and leaves the
signer's tracked configuration intact. The measured signer binary also fits the
existing 2 MiB app slot.

## Host checks

```sh
~/.platformio/penv/bin/python -m unittest discover -s crypto-benchmark/tests -v
```

These cover independent signature verification, rejection of invalid/incomplete
measurement groups, selected-slot-only flashing, invalid partition checksums/OTA CRCs, and oversized
images. Flash tests use a simulated tool and do not touch hardware.

## Production regression target

The production improvements and validation are described in
[PERFORMANCE.md](../PERFORMANCE.md). This target uses only public synthetic keys
(scalars 1 and 2); it does not include the local key fixture or access NVS.

```sh
crypto-benchmark/scripts/pio.sh run -d crypto-benchmark -e regression
~/.platformio/penv/bin/python crypto-benchmark/scripts/flash_app.py \
  crypto-benchmark/.pio/build/regression/firmware.bin
~/.platformio/penv/bin/python crypto-benchmark/scripts/regression.py
```

The runner records checks and independently verifies all event signatures. Cache
expiry uses a controlled clock so five-minute expiry and clock wraparound can be
tested immediately. Measured operation timing still uses the real microsecond clock.
Restore the benchmark using the app-only flash command above, or the signer using
the restore instructions. The original measurements in `results/` are historical;
new production regression results are in `results/production-regression.log`.
