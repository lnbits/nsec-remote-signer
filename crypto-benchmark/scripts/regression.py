#!/usr/bin/env python3
"""Run the offline production-crypto regression firmware; verify signatures on host."""
import argparse
from pathlib import Path
import time
import serial
from verify import verify

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--port', default='/dev/cu.usbmodem1101')
p.add_argument('--output', type=Path, default=Path('crypto-benchmark/results/production-regression.log'))
a = p.parse_args()
a.output.parent.mkdir(parents=True, exist_ok=True)
checks = signatures = 0
failed = False
with serial.Serial(a.port, 115200, timeout=1) as device, a.output.open('w') as log:
    time.sleep(2)
    device.reset_input_buffer()
    device.write(b'G')
    deadline = time.monotonic() + 180
    while time.monotonic() < deadline:
        line = device.readline().decode('utf-8', errors='replace').strip()
        if not line:
            continue
        log.write(line + '\n')
        log.flush()
        if line.startswith('VERIFY,'):
            _, public, digest, signature = line.split(',')
            valid = verify(public, digest, signature)
            device.write(b'Y' if valid else b'N')
            signatures += 1
            failed |= not valid
        elif line.startswith('CHECK,'):
            checks += 1
            failed |= not line.endswith(',PASS')
            if line.endswith(',FAIL'):
                print(line, flush=True)
        elif line.startswith(('TIMING,','BACKEND,','HEAP,')):
            print(line, flush=True)
        elif line.startswith('DONE,'):
            _, count, failures = line.split(',')
            if int(count) != checks or int(failures) or failed or signatures < 12:
                raise SystemExit(f'Regression failed/incomplete: {checks} checks, {signatures} signatures; {line}')
            print(f'PASS: {checks} checks; {signatures} independently verified signatures.')
            break
        elif 'Guru Meditation' in line or 'assert failed' in line:
            raise SystemExit(line)
    else:
        raise SystemExit('Timed out waiting for regression results')
