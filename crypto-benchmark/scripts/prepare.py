#!/usr/bin/env python3
"""Reuse the signer's installed dependencies; isolate PlatformIO cache writes."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

project=Path(__file__).resolve().parents[1]
repo=project.parent
installed=Path(os.environ.get('PIO_INSTALLED_CORE',str(Path.home()/'.platformio')))
core=Path(os.environ.get('BENCH_PIO_CORE','/private/tmp/crypto-benchmark-pio'))
platform=installed/'platforms/espressif32@6.12.0'
if not platform.exists():
    raise SystemExit('Install platformio/espressif32@6.12.0 before preparing this benchmark.')
(core/'platforms').mkdir(parents=True,exist_ok=True)
(core/'packages').mkdir(exist_ok=True)
if not (core/'platforms/espressif32').exists():
    shutil.copytree(platform,core/'platforms/espressif32')
for package in (installed/'packages').iterdir():
    dest=core/'packages'/package.name
    if package.is_dir() and not dest.exists():dest.symlink_to(package)
libs=repo/'.pio/libdeps/esp32-s3-n16r8v'
ubtc=libs/'uBitcoin@src-145273bbae45fe504167fd6fe0ebe9ce'
expected='877542fdc16319dd92a7d2a679ea9dacce474bd2'
if not ubtc.exists():raise SystemExit('Build the signer dependencies first; see README for the pinned uBitcoin revision.')
revision=subprocess.check_output(['git','-C',str(ubtc),'rev-parse','HEAD'],text=True).strip()
if revision!=expected:raise SystemExit('uBitcoin revision differs from the measured baseline; do not silently replace it.')

def hashes(root):
    return {str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(root.rglob('*')) if p.is_file() and '.git' not in p.relative_to(root).parts and '.pio' not in p.relative_to(root).parts
            and p.suffix in ('.h','.hpp','.c','.cpp','.ini','.json','.properties')}
manifest={
    'source_revision':subprocess.check_output(['git','-C',str(repo),'rev-parse','HEAD'],text=True).strip(),
    'platform':'espressif32@6.12.0', 'uBitcoin_revision':revision,
    'compiler':'xtensa-esp32s3 GCC 8.4.0+2021r2-patch5',
    'framework':json.loads((installed/'packages/framework-arduinoespressif32/package.json').read_text())['version'],
    'baseline_origin':(project/'baseline/README.md').read_text().splitlines()[0],
    'baseline_sources':{**{'lib/nostr/'+k:v for k,v in hashes(project/'baseline/nostr').items()},**{'lib/aes/'+k:v for k,v in hashes(project/'baseline/aes').items()}},
    'dependency_sources':{name:hashes(path) for name,path in [('uBitcoin',ubtc),('ArduinoJson',libs/'ArduinoJson'),('gmp-ino',libs/'gmp-ino')]},
    'board_sha256':hashlib.sha256((repo/'boards/esp32-s3-n16r8v.json').read_bytes()).hexdigest(),
}
(project/'results').mkdir(exist_ok=True)
manifest['benchmark_sources']=hashes(project/'src')
manifest['benchmark_config_sha256']=hashlib.sha256((project/'platformio.ini').read_bytes()).hexdigest()
for label,path in [('benchmark',project/'.pio/build/benchmark/firmware.bin'),('signer',repo/'.pio/build/esp32-s3-n16r8v/firmware.bin')]:
    if path.exists():
        manifest[label+'_firmware_bytes']=path.stat().st_size
        manifest[label+'_firmware_sha256']=hashlib.sha256(path.read_bytes()).hexdigest()
import importlib.metadata
manifest['host_validation']={}
for name in ['ecdsa','pyserial']:
    try: manifest['host_validation'][name]=importlib.metadata.version(name)
    except importlib.metadata.PackageNotFoundError: manifest['host_validation'][name]='not installed in this Python environment'
manifest['host_validation']['python']=__import__('sys').version.split()[0]
(project/'.local').mkdir(exist_ok=True)
(project/'.local/build-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
# An override, not an edit to the signer's tracked configuration.
(project/'.local').mkdir(exist_ok=True)
(project/'.local/signer.ini').write_text('[platformio]\nextra_configs = '+str(repo/'platformio.ini')+'\n[env:esp32-s3-n16r8v]\nplatform = espressif32@6.12.0\n')
print('Prepared isolated PlatformIO core and recorded baseline source hashes.')
