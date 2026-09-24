#!/usr/bin/env python3
"""Produce a report only for a complete three-boot full run."""
import csv
import hashlib
import json
from pathlib import Path
import statistics
import sys

root=Path(sys.argv[1] if len(sys.argv)>1 else 'results')
with (root/'samples.csv').open() as f: rows=list(csv.DictReader(f))
with (root/'summary.csv').open() as f: summaries=list(csv.DictReader(f))
metadata=json.loads((root/'device.json').read_text())
manifest=json.loads((root/'build-manifest.json').read_text())
assert len(rows)==3*67*106, 'Expected 21,306 first/warmup/measured rows'
assert len(summaries)==201 and set(metadata)=={'1','2','3'}, 'Expected 67 cases on three boots'
assert {r['boot'] for r in rows}=={'1','2','3'}
for boot in ('1','2','3'):
    assert sum(r['valid']=='0' for r in rows if r['boot']==boot)==metadata[boot]['failed_operations']
# Summary generator already invalidates incomplete or duplicate iteration sets.
valid_keys={(s['boot'],s['case'],s['bytes']) for s in summaries if s['status']=='PASS'}
failed=sorted({s['case']+' / '+s['bytes']+' bytes' for s in summaries if s['status']!='PASS'})

def median(name,n):
    assert all((str(boot),name,str(n)) in valid_keys for boot in (1,2,3)), f'Invalid comparison: {name}/{n}'
    return statistics.median(int(r['us']) for r in rows if r['case']==name and int(r['bytes'])==n and int(r['iteration'])>=0)

def mean(name,n):
    return statistics.mean(int(r['us']) for r in rows if r['case']==name and int(r['bytes'])==n and int(r['iteration'])>=0)

def ms(value):return f'{value/1000:,.3f}'

def comparison(title,a,b,n):
    x,y=median(a,n),median(b,n)
    return f'| {title} | {n or "—"} | {ms(x)} | {ms(y)} | {x/y:.2f}× | {(1-y/x)*100:.1f}% |'

lines=['# On-device crypto benchmark results','',
       'Measured on the attached ESP32-S3 Guition board at 240 MHz, with 8 MiB PSRAM. '
       'Three fresh boots; each of 67 cases has a first call, five warmups, and 100 measured operations. '
       'The comparisons below use medians pooled across the 300 measured operations per case.','',
       '## Findings','',
       'The dominant avoidable cost is repeated NIP-44 shared-secret generation. '
       'Schnorr signing is also substantial. AES is much cheaper in absolute time for these payloads; '
       'accelerating AES benefits the NIP-04 primitive but does not accelerate the NIP-44 path, which uses ChaCha20.','',
       '| Comparison | Payload bytes | Baseline ms | Alternative ms | Speedup | Time reduction |',
       '| --- | ---: | ---: | ---: | ---: | ---: |']
for n in (32,256,1024,4096):lines.append(comparison('NIP-44 encrypt: reuse shared secret','nip44_encrypt_baseline','nip44_encrypt_cached_secret',n))
for n in (32,256,1024,4096):lines.append(comparison('Offline signing request: cached secret + event helper','request_baseline','request_cached_secret_fast_event',n))
lines+=['','Response encryption uses fresh nonces, so response-signing work varies between samples. '
        'Two timing bands are visible; the mean provides additional context alongside the median and per-boot p95.','',
        '| Request payload bytes | Baseline mean ms | Alternative mean ms | Mean time reduction |',
        '| ---: | ---: | ---: | ---: |']
for n in (32,256,1024,4096):
    a,b=mean('request_baseline',n),mean('request_cached_secret_fast_event',n)
    lines.append(f'| {n} | {ms(a)} | {ms(b)} | {(1-b/a)*100:.1f}% |')
lines+=['','The request sequence includes request decryption/parsing, event signing, and response encryption/signing. '
        'It excludes relay, WiFi, UI, and user-confirmation time; these speedups are not whole-device responsiveness claims.','',
        '## Primitive and secondary comparisons','',
        '| Comparison | Payload bytes | Baseline ms | Alternative ms | Speedup | Time reduction |',
        '| --- | ---: | ---: | ---: | ---: | ---: |',
        comparison('Full shared-secret setup: compressed public key','shared_secret_baseline','shared_secret_compressed',0),
        comparison('Public-key reconstruction: compressed parser','public_reconstruct_gmp','public_parse_compressed',0),
        comparison('Schnorr: fresh vs reused key object','schnorr_fresh_key','schnorr_reused_key',32)]
for n in (32,256,1024,4096):lines.append(comparison('AES-256-CBC encrypt: mbedTLS','aes_baseline_encrypt','aes_mbedtls_encrypt',n))
for n in (32,256,1024,4096):lines.append(comparison('AES-256-CBC decrypt: mbedTLS','aes_baseline_decrypt','aes_mbedtls_decrypt',n))
lines+=['', '| Operation | Median ms |', '| --- | ---: |']
for name,n,title in [('public_key_derive',0,'Construct key and derive public key'),('public_key_getter',0,'Read already-derived public key'),('ecdh_parsed',0,'ECDH with parsed keys'),('schnorr_verify',32,'Schnorr verification on ESP32'),('event_baseline',256,'Existing 256-byte event helper'),('event_reused_key_no_extra_pub',256,'Benchmark 256-byte event helper'),('event_logging_redacted',256,'256-byte event with redacted USB logging (stress case)')]:
    lines.append(f'| {title} | {ms(median(name,n))} |')
lines+=['',
        'The key constructor derives the public point; `publicKey()` is a cached getter. '
        'Removing that getter is not a meaningful optimization. The application already caches event-signing key objects, '
        'so the fresh-versus-reused primitive comparison must not be presented as an additional production saving. '
        'The fixed-digest Schnorr case and event cases have different messages/nonces and need not have identical timings.','',
        '## Correctness and limitations','',
        f'- {len(rows):,} raw operations recorded. {len(valid_keys)} of 201 boot/case groups passed all checks; '
        f'{len(summaries)-len(valid_keys)} were excluded. Invalid cases: '+', '.join(failed)+'.',
        '- NIP-04 round trips returned the plaintext prefix plus trailing bytes (for example, 48 bytes for a 32-byte message). The existing wrapper ignores the Base64 decoder\'s returned length and uses whitespace trimming rather than PKCS#7 unpadding. Their raw timings are retained for diagnostics, '
        'but no speedup is claimed for the complete NIP-04 wrapper. The AES primitive passed its independent checks.',
        '- All non-NIP-04 operations must pass their per-operation checks to appear in these comparisons. '
        'Every generated signature is independently checked on the host, after the measured interval; event hashes and encryption round trips are checked on-device.',
        '- The baseline NIP-04 allocation leaks are reclaimed by the harness after timing and validation. '
        'Baseline log text construction remains; sensitive serial output is suppressed. The logging comparison uses same-length dots and flushes USB, '
        'using per-byte writes rather than production bulk string writes. This is a logging stress case, not a measurement of production logging latency.',
        '- Inputs are fixed ASCII fixtures with exact byte-length assertions. The event optimization is benchmark-only and is not general JSON serialization. '
        'The request fixture uses the supplied key for both event and transport signing; the production app can use separate keys.',
        '- "First call" is recorded after clearing application-level caches, not a processor cache flush. '
        'Cached-secret comparisons pass a precomputed secret directly and assume an established peer; real cache lookup/invalidation overhead is not included. Cold setup must still be paid and is measured separately.',
        '- The tests establish equivalence for these fixtures, not full NIP protocol conformance. No cryptographic algorithms or nonce policies were changed.',
        '', '## Recommended order of work','',
        '1. Integrate a bounded NIP-44 shared-secret cache keyed by the local key identity and peer public key, '
        'with invalidation when keys change. This has the largest measured impact; keep cold setup visible.',
        '2. Use the existing library\'s compressed-point parser in the uncached path instead of GMP reconstruction. '
        'This gives a smaller but repeatable cold-connection improvement.',
        '3. If NIP-04 matters, fix its round-trip defects and leaked buffers first, then consider the verified mbedTLS AES path. '
        'Do not integrate a cipher-only speedup as though it fixes the wrapper.',
        '4. Review production logging and then investigate Schnorr scalar intermediates: the current implementation uses `PrivateKey` for challenge/result scalars, whose constructors also derive public points. This is a future optimization candidate, not a measured change here. '
        'This experiment does not replace or weaken the signing algorithm.',
        '', '## Build and device state','',
        f'- Platform: {manifest["platform"]}; Arduino package: `{manifest["framework"]}`; compiler: {manifest["compiler"]}.',
        f'- uBitcoin: `{manifest["uBitcoin_revision"]}`. SDK hardware AES enabled on all three boots: '+str(all(metadata[b].get('mbedtls_hardware_aes')=='1' for b in metadata))+'.',
        f'- Benchmark binary: {manifest["benchmark_firmware_bytes"]:,} bytes; unchanged signer binary: {manifest["signer_firmware_bytes"]:,} bytes. Both builds passed.',
        '- Only the active application at `0x10000` was flashed. The existing partition table, bootloader, OTA metadata, NVS, and filesystem partitions were preserved. '
        'The benchmark remains installed. Its Arduino NVS initialization is linker-wrapped out; linked-code evidence is saved in `results/nvs-startup-guard.txt`.',
        '- See [README.md](README.md) for repeatable commands, method details, and signer restoration. '
        'Per-boot p95/min/max/throughput/heap values are in [summary.csv](results/summary.csv); '
        'all observations are in [samples.csv](results/samples.csv). Source hashes and build logs are in `results/`.','']
audit_path=root/'capture-audit.json'
if audit_path.exists():
    audit=json.loads(audit_path.read_text())
    if audit.get('selected_samples_sha256')==hashlib.sha256((root/'samples.csv').read_bytes()).hexdigest():
        lines[4:4]=['An initial third-pass capture lost two serial sample records. An additional complete boot replaced that pass. The rejected capture is retained in `results/rejected-pass-3/`; all figures below use three complete passes.','']
(root.parent/'RESULTS.md').write_text('\n'.join(lines))
print('Wrote',root.parent/'RESULTS.md')
