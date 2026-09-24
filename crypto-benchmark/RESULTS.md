# On-device crypto benchmark results

This is the historical pre-integration comparison. Production changes and their
validation are documented in [PERFORMANCE.md](../PERFORMANCE.md).

Measured on the attached ESP32-S3 Guition board at 240 MHz, with 8 MiB PSRAM. Three fresh boots; each of 67 cases has a first call, five warmups, and 100 measured operations. The comparisons below use medians pooled across the 300 measured operations per case.

An initial third-pass capture lost two serial sample records. An additional complete boot replaced that pass. The rejected capture is retained in `results/rejected-pass-3/`; all figures below use three complete passes.

## Findings

The dominant avoidable cost is repeated NIP-44 shared-secret generation. Schnorr signing is also substantial. AES is much cheaper in absolute time for these payloads; accelerating AES benefits the NIP-04 primitive but does not accelerate the NIP-44 path, which uses ChaCha20.

| Comparison | Payload bytes | Baseline ms | Alternative ms | Speedup | Time reduction |
| --- | ---: | ---: | ---: | ---: | ---: |
| NIP-44 encrypt: reuse shared secret | 32 | 134.303 | 2.527 | 53.15× | 98.1% |
| NIP-44 encrypt: reuse shared secret | 256 | 135.168 | 3.301 | 40.95× | 97.6% |
| NIP-44 encrypt: reuse shared secret | 1024 | 137.382 | 5.240 | 26.22× | 96.2% |
| NIP-44 encrypt: reuse shared secret | 4096 | 146.291 | 13.197 | 11.09× | 91.0% |
| Offline signing request: cached secret + event helper | 32 | 543.385 | 239.175 | 2.27× | 56.0% |
| Offline signing request: cached secret + event helper | 256 | 546.247 | 241.781 | 2.26× | 55.7% |
| Offline signing request: cached secret + event helper | 1024 | 515.207 | 249.722 | 2.06× | 51.5% |
| Offline signing request: cached secret + event helper | 4096 | 597.587 | 287.860 | 2.08× | 51.8% |

Response encryption uses fresh nonces, so response-signing work varies between samples. Two timing bands are visible; the mean provides additional context alongside the median and per-boot p95.

| Request payload bytes | Baseline mean ms | Alternative mean ms | Mean time reduction |
| ---: | ---: | ---: | ---: |
| 32 | 524.296 | 258.886 | 50.6% |
| 256 | 527.805 | 261.380 | 50.5% |
| 1024 | 496.001 | 229.978 | 53.6% |
| 4096 | 578.134 | 307.474 | 46.8% |

The request sequence includes request decryption/parsing, event signing, and response encryption/signing. It excludes relay, WiFi, UI, and user-confirmation time; these speedups are not whole-device responsiveness claims.

## Primitive and secondary comparisons

| Comparison | Payload bytes | Baseline ms | Alternative ms | Speedup | Time reduction |
| --- | ---: | ---: | ---: | ---: | ---: |
| Full shared-secret setup: compressed public key | — | 131.502 | 114.198 | 1.15× | 13.2% |
| Public-key reconstruction: compressed parser | — | 38.997 | 21.806 | 1.79× | 44.1% |
| Schnorr: fresh vs reused key object | 32 | 153.050 | 134.865 | 1.13× | 11.9% |
| AES-256-CBC encrypt: mbedTLS | 32 | 0.100 | 0.071 | 1.40× | 28.5% |
| AES-256-CBC encrypt: mbedTLS | 256 | 0.743 | 0.073 | 10.11× | 90.1% |
| AES-256-CBC encrypt: mbedTLS | 1024 | 2.970 | 0.086 | 34.74× | 97.1% |
| AES-256-CBC encrypt: mbedTLS | 4096 | 11.854 | 0.147 | 80.37× | 98.8% |
| AES-256-CBC decrypt: mbedTLS | 32 | 0.170 | 0.071 | 2.38× | 57.9% |
| AES-256-CBC decrypt: mbedTLS | 256 | 1.312 | 0.076 | 17.15× | 94.2% |
| AES-256-CBC decrypt: mbedTLS | 1024 | 5.231 | 0.092 | 56.55× | 98.2% |
| AES-256-CBC decrypt: mbedTLS | 4096 | 20.906 | 0.168 | 124.44× | 99.2% |

| Operation | Median ms |
| --- | ---: |
| Construct key and derive public key | 18.190 |
| Read already-derived public key | 0.003 |
| ECDH with parsed keys | 74.056 |
| Schnorr verification on ESP32 | 176.444 |
| Existing 256-byte event helper | 136.072 |
| Benchmark 256-byte event helper | 135.577 |
| 256-byte event with redacted USB logging (stress case) | 170.123 |

The key constructor derives the public point; `publicKey()` is a cached getter. Removing that getter is not a meaningful optimization. The application already caches event-signing key objects, so the fresh-versus-reused primitive comparison must not be presented as an additional production saving. The fixed-digest Schnorr case and event cases have different messages/nonces and need not have identical timings.

## Correctness and limitations

- 21,306 raw operations recorded. 177 of 201 boot/case groups passed all checks; 24 were excluded. Invalid cases: nip04_decrypt_baseline / 1024 bytes, nip04_decrypt_baseline / 256 bytes, nip04_decrypt_baseline / 32 bytes, nip04_decrypt_baseline / 4096 bytes, nip04_encrypt_baseline / 1024 bytes, nip04_encrypt_baseline / 256 bytes, nip04_encrypt_baseline / 32 bytes, nip04_encrypt_baseline / 4096 bytes.
- NIP-04 round trips returned the plaintext prefix plus trailing bytes (for example, 48 bytes for a 32-byte message). The existing wrapper ignores the Base64 decoder's returned length and uses whitespace trimming rather than PKCS#7 unpadding. Their raw timings are retained for diagnostics, but no speedup is claimed for the complete NIP-04 wrapper. The AES primitive passed its independent checks.
- All non-NIP-04 operations must pass their per-operation checks to appear in these comparisons. Every generated signature is independently checked on the host, after the measured interval; event hashes and encryption round trips are checked on-device.
- The baseline NIP-04 allocation leaks are reclaimed by the harness after timing and validation. Baseline log text construction remains; sensitive serial output is suppressed. The logging comparison uses same-length dots and flushes USB, using per-byte writes rather than production bulk string writes. This is a logging stress case, not a measurement of production logging latency.
- Inputs are fixed ASCII fixtures with exact byte-length assertions. The event optimization is benchmark-only and is not general JSON serialization. The request fixture uses the supplied key for both event and transport signing; the production app can use separate keys.
- "First call" is recorded after clearing application-level caches, not a processor cache flush. Cached-secret comparisons pass a precomputed secret directly and assume an established peer; real cache lookup/invalidation overhead is not included. Cold setup must still be paid and is measured separately.
- The tests establish equivalence for these fixtures, not full NIP protocol conformance. No cryptographic algorithms or nonce policies were changed.

## Recommended order of work

1. Integrate a bounded NIP-44 shared-secret cache keyed by the local key identity and peer public key, with invalidation when keys change. This has the largest measured impact; keep cold setup visible.
2. Use the existing library's compressed-point parser in the uncached path instead of GMP reconstruction. This gives a smaller but repeatable cold-connection improvement.
3. If NIP-04 matters, fix its round-trip defects and leaked buffers first, then consider the verified mbedTLS AES path. Do not integrate a cipher-only speedup as though it fixes the wrapper.
4. Review production logging and then investigate Schnorr scalar intermediates: the current implementation uses `PrivateKey` for challenge/result scalars, whose constructors also derive public points. This is a future optimization candidate, not a measured change here. This experiment does not replace or weaken the signing algorithm.

## Build and device state

- Platform: espressif32@6.12.0; Arduino package: `3.20017.241212+sha.dcc1105b`; compiler: xtensa-esp32s3 GCC 8.4.0+2021r2-patch5.
- uBitcoin: `877542fdc16319dd92a7d2a679ea9dacce474bd2`. SDK hardware AES enabled on all three boots: True.
- Benchmark binary: 644,704 bytes; unchanged signer binary: 1,627,200 bytes. Both builds passed.
- Only the active application at `0x10000` was flashed. The existing partition table, bootloader, OTA metadata, NVS, and filesystem partitions were preserved. The benchmark remains installed. Its Arduino NVS initialization is linker-wrapped out; linked-code evidence is saved in `results/nvs-startup-guard.txt`.
- See [README.md](README.md) for repeatable commands, method details, and signer restoration. Per-boot p95/min/max/throughput/heap values are in [summary.csv](results/summary.csv); all observations are in [samples.csv](results/samples.csv). Source hashes and build logs are in `results/`.
