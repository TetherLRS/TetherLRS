#!/usr/bin/env bash
# TetherLRS link simulation: builds both ends' firmware for this machine and runs every scenario of sim.cpp, or the
# ones named, half the machine's processors at a time.
#   firmware/test/sim/run.sh [scenario ...]
# SIM_OUT=<directory> keeps what is built there, SIM_JOBS=<number> runs that many at a time. The exit status is not 0
# if something does not build or fails.
set -u
cd "$(dirname "$0")"
OUT=${SIM_OUT:-$(mktemp -d)}
ENDS="tx rx tx-lr rx-lr tx-1r rx-1r tx-1 rx-1 tx-lr1 rx-lr1"
for end in $ENDS; do mkdir -p "$OUT/$end"; done
JOBS=${SIM_JOBS:-$(( ($(nproc) + 1) / 2 ))}
SRC=../../src
export OUT
export FLAGS="-O1 -g1 -fPIC -fno-gnu-unique -fvisibility=hidden -funsigned-char -w -Ifake -D ESP32"

obj() { # tx or rx, -lr with two LR1121 instead of two SX1280, -1r with one reset pin for both, -1 and -lr1 with one radio; source
    case $1 in
        *-lr) board=GENERIC_LR1121_TD_ESP32;;
        *-lr1) board=GENERIC_C3_LR1121_ESP32C3;;
        *-1r) board=GEN_2400_TD_PA_PWM_14_V1_ESP32;;
        *-1) board=GEN_C3_2400_PA_V1_ESP32C3;;
        *) board=GENERIC_2400_TD_PA_ESP32;;
    esac
    flags="$FLAGS -D RX_ELRS_$board"
    case $1 in tx*) flags="$flags -D TLRS_RX_AS_TX -D SIM_TX -D DEVICE_HAS_I2C_DISPLAY";; esac
    o="$OUT/$1/$(basename "$2").o"
    case $2 in *.c) gcc -std=gnu11 $flags -c "$2" -o "$o";; *) g++ -std=gnu++17 $flags -c "$2" -o "$o";; esac
}
export -f obj
{
    for end in $ENDS; do
        case $end in *-lr*) chip=lr11xx;; *) chip=sx128x;; esac
        for f in common/common_types.cpp common/libs/utils.cpp common/crypto.cpp \
                 common/thirdparty/monocypher/src/monocypher.c modules/stm32ll-lib/src/stdstm32.c modules/sx12xx-lib/src/$chip.cpp; do
            printf '%s\0%s\0' $end $SRC/$f
        done
        printf '%s\0%s\0' $end node.cpp
    done
} | xargs -0 -n2 -P $JOBS bash -c 'obj "$1" "$2"' _ || exit 1
for end in $ENDS; do g++ -shared -Wl,-Bsymbolic -o "$OUT/$end.so" "$OUT/$end"/*.o || exit 1; done
g++ -std=c++17 -O1 -g1 -Wall -o "$OUT/sim" sim.cpp -ldl || exit 1

one() { "$OUT/sim" "$OUT" "$1" > "$OUT/$1.log" 2>&1; status=$?; cat "$OUT/$1.log"; [ $status -eq 0 ] || { echo "$1: exit $status"; exit 1; }; }
export -f one
if [ $# -gt 0 ]; then printf '%s\n' "$@"; else "$OUT/sim"; fi | xargs -n1 -P $JOBS bash -c 'one "$1"' _
status=$?
[ -n "${SIM_OUT:-}" ] || rm -rf "$OUT"
[ $status -eq 0 ]
