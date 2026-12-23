#!/usr/bin/env bash
# TetherLRS host tests: builds and runs every test_*.cpp here against the firmware sources, with the host's g++, half
# the machine's processors at a time.
#   firmware/test/run_tests.sh
# The exit status is not 0 if a test does not build or fails.
set -u
cd "$(dirname "$0")"
OUT=$(mktemp -d)
one() {
    t=$1; o=$2/${t%.cpp}
    if ! g++ -std=c++17 -Wall -I../src/common -I../src/tx "$t" -o "$o"; then echo "$t: does not build"; return 1; fi
    if "$o" > "$o.log" 2>&1; then
        echo "$t: ok ($(grep -c -i "ok\|pass" "$o.log") checks reported)"
    else
        echo "$t: FAILED"; cat "$o.log"; return 1
    fi
}
export -f one
printf '%s\n' test_*.cpp | xargs -P $(( ($(nproc) + 1) / 2 )) -I{} bash -c 'one "$1" "$2"' _ {} "$OUT"
status=$?
rm -rf "$OUT"
[ $status -eq 0 ]
