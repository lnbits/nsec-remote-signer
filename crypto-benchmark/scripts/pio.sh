#!/bin/sh
set -eu
# Isolate PlatformIO's locks/cache; reuse installed packages without upgrading them.
export PLATFORMIO_CORE_DIR="${BENCH_PIO_CORE:-/private/tmp/crypto-benchmark-pio}"
exec "${PIO_BIN:-$HOME/.platformio/penv/bin/pio}" "$@"
