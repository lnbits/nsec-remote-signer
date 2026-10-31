#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
"${CXX:-c++}" -std=c++11 -Wall -Wextra -fsanitize=address,undefined -I.pio/libdeps/esp32-s3-n16r8v/ArduinoJson/src tests/client_policy.cpp -o "$test_dir/policy"
"$test_dir/policy"
