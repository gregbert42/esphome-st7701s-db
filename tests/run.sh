#!/usr/bin/env bash
# Tests for the timing and area helpers. They run on a computer, no board needed.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp)
trap 'rm -f "$out"' EXIT
for t in test_db_timing test_db_areas; do
  g++ -std=c++17 -Wall -Werror -I components/st7701s_db "tests/$t.cpp" -o "$out"
  "$out"
done
