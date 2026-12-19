#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
if [ "$(uname)" = Darwin ] && command -v brew >/dev/null; then
  export OPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-$(brew --prefix openssl@3)}"
  export OPENSSL="${OPENSSL:-$OPENSSL_ROOT_DIR/bin/openssl}"
fi
cmake -S tests/nostr -B "$test_dir" -DMBEDTLS_DIR="${MBEDTLS_DIR:-}"
cmake --build "$test_dir" --parallel 4 --target relay_reliability
"$test_dir/relay_reliability"
if [ "${1:-}" = "--interop" ]; then
  node tests/nostr/interop.mjs "$test_dir/relay_reliability"
fi
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -pthread -fsanitize=address,undefined \
  -Isrc tests/worker_session.cpp -o "$test_dir/worker-session"
"$test_dir/worker-session"
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Itests/wifi_stubs -Isrc tests/wifi_recovery.cpp -o "$test_dir/wifi-recovery"
"$test_dir/wifi-recovery"
