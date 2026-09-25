#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Isrc -Ilib/nostr -I.pio/libdeps/esp32-s3-n16r8v/ArduinoJson/src \
  tests/relay_reliability.cpp -o "$test_dir/relay-reliability"
"$test_dir/relay-reliability"
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Itests/relay_stubs -Isrc tests/relay_socket.cpp -o "$test_dir/relay-socket"
"$test_dir/relay-socket"
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -pthread -fsanitize=address,undefined \
  -Isrc tests/worker_session.cpp -o "$test_dir/worker-session"
"$test_dir/worker-session"
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Isrc tests/wifi_recovery.cpp -o "$test_dir/wifi-recovery"
"$test_dir/wifi-recovery"
