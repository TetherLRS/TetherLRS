#!/usr/bin/env bash
# TetherLRS host tests: builds and runs every test_*.cpp here against the firmware sources, with the host's g++, half
# the machine's processors at a time. A test with lines "// build: <flags>" is built and run once for each of them, one
# with "// needs: <path>" is left out where that is not there: code which is generated.
#   firmware/test/run_tests.sh [test_name.cpp ...]
# The exit status is not 0 if a test does not build or fails.
set -u
cd "$(dirname "$0")"
OUT=$(mktemp -d)
one() { # test, flags, output directory
    t=$1; o=$(mktemp -p "$3"); name="$t${2:+ ($2)}"
    g++ -std=c++17 -Wall -I../src/common -I../src/tx $2 "$t" -o "$o" 2> "$o.err"; built=$?
    grep -v "is valid for C++/ObjC++ but not for C" "$o.err" >&2 # of tests with files in C
    if [ $built -ne 0 ]; then echo "$name: does not build"; return 1; fi
    if "$o" > "$o.log" 2>&1; then
        echo "$name: ok ($(grep -c -i "ok\|pass" "$o.log") checks reported)"
    else
        echo "$name: FAILED"; cat "$o.log"; return 1
    fi
}
export -f one
[ $# -gt 0 ] || set -- test_*.cpp
for t; do
    needs=$(sed -n 's|^// needs: *||p' "$t" | tr -d '\r')
    if [ -n "$needs" ] && [ ! -e "$needs" ]; then echo "$t: left out, it needs $needs" >&2; continue; fi
    flags=$(sed -n 's|^// build: *||p' "$t" | tr -d '\r')
    printf '%s\n' "$flags" | while IFS= read -r f; do printf '%s\0%s\0' "$t" "$f"; done
done | xargs -0 -n2 -P $(( ($(nproc) + 1) / 2 )) bash -c 'one "$2" "$3" "$1"' _ "$OUT"
status=$?
rm -rf "$OUT"
[ $status -eq 0 ]
