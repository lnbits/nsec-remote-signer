#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
"${CXX:-c++}" -std=c++11 -Wall -Wextra -pedantic -fsanitize=address,undefined \
  -Itests/settings_ui/stubs -Isrc tests/event_kinds.cpp src/event_kinds.cpp -o "$test_dir/event-kinds"
"$test_dir/event-kinds"
