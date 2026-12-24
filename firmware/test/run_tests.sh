#!/usr/bin/env bash
# TetherLRS host tests: builds and runs every test_*.cpp here against the firmware sources, with the host's g++, half
# the machine's processors at a time. A test with lines "// build: <flags>" is built and run once for each of them.
#   firmware/test/run_tests.sh
# The exit status is not 0 if a test does not build or fails.
set -u
cd "$(dirname "$0")"
OUT=$(mktemp -d)
one() { # test, flags, output directory
    t=$1; o=$(mktemp -p "$3"); name="$t${2:+ ($2)}"
    if ! g++ -std=c++17 -Wall -I../src/common -I../src/tx $2 "$t" -o "$o"; then echo "$name: does not build"; return 1; fi
    if "$o" > "$o.log" 2>&1; then
        echo "$name: ok ($(grep -c -i "ok\|pass" "$o.log") checks reported)"
    else
        echo "$name: FAILED"; cat "$o.log"; return 1
    fi
}
export -f one
for t in test_*.cpp; do
    flags=$(sed -n 's|^// build: *||p' "$t")
    printf '%s\n' "$flags" | while IFS= read -r f; do printf '%s\0%s\0' "$t" "$f"; done
done | xargs -0 -n2 -P $(( ($(nproc) + 1) / 2 )) bash -c 'one "$2" "$3" "$1"' _ "$OUT"
status=$?
rm -rf "$OUT"
[ $status -eq 0 ]
