#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Isrc -I.pio/libdeps/esp32-s3-n16r8v/Nostr/src -DNOSTR_ENABLE_NIP04 -I.pio/libdeps/esp32-s3-n16r8v/ArduinoJson/src \
  tests/json_performance.cpp -o "$test_dir/json-performance"
"$test_dir/json-performance"
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Isrc -I.pio/libdeps/esp32-s3-n16r8v/Nostr/src -DNOSTR_ENABLE_NIP04 -I.pio/libdeps/esp32-s3-n16r8v/ArduinoJson/src \
  tests/json_writer.cpp -o "$test_dir/json-writer"
"$test_dir/json-writer"
