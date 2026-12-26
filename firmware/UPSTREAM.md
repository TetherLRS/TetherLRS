# What is new at mLRS and ExpressLRS

TetherLRS began from [mLRS](https://github.com/olliw42/mLRS) at `1eca7374` (October 2026). Its patches do not apply to
our tree any more, but what they repair can be in our code too. `python firmware/tools/upstream.py` lists the commits
after the last one looked at, the boards of mLRS without a build here, what ExpressLRS changed in its radio drivers,
power and channels, and what is new or different among its boards (its targets repo, our submodule
`firmware/elrs-targets`). It runs by hand, before a release at the least; after reading what it lists, bring the two lines
below and the tables up to date.

- Last commit looked at, mLRS: `9e1f3706` (20 December 2026)
- Last commit looked at, ExpressLRS: `ae3e588b` (23 December 2026)

## In our code

| mLRS | What | Here |
|---|---|---|
| `9be4e80e` | two radios on one SPI: an interrupt cut into the other radio's transfer | the interrupts only mark, the main loop reads |
| `6d2e5ae9` | DroneCAN: the memory pool aligned to 8 bytes | taken |
| `166fc0f4` | ESP32: settings not stored after an update from a page that kept another boot loader | taken, in another way |
| `9d7d5158` | less stack for the encryption | taken |
| `36345686` | a watchdog on STM32 | on every board, with a safe start after three failed ones |
| `2ab376af`, `c26867c5` | STM32WLE: the radio's interrupt is level triggered | cleared in the interrupt |
| `8078f43a` | a new session key after a lost link, also without authentication | a new key on every connect, at every level |
| `f4f7fa1a` | the bind with 1 mW at least | taken |
| `88807d0a` | sx12xx-lib: no double arithmetic for the SX126x's FSK, 2 kB | taken |
| `a52ab006` | rx-R9MM: clock and boot loader | had it |
| `c7d189b1`, `73fe8307` | the XRC NOVALINK 433 and 924 boards | taken; their note: the receiver of the 924 does not work well yet |

| ExpressLRS | What | Here |
|---|---|---|
| `911ebbd4` | LR1121: an FSK frame sent straight from receiving is now and then its preamble alone | taken |
| `4c5aac17`, `25befce3`, `86ccba77` | LR2021: the oscillator's start, the chip's patch, the duty cycle at 24 dBm on 2.4 GHz | had them |
| `581ac084` | SX1280 without a BUSY pin: it can hang after a frame | those boards are not built here |

## Not needed

- **The RC side**: CRSF, its telemetry sensors and bridge, mBridge, the Lua scripts, the flight modes' names (`acd47106`,
  `b81f31c4`, `796477b9`, `a2b29c7e`, `5e256c1b` and others). TetherLRS carries no RC.
- **RadioMaster GX10, AX12 and TX16S MK3 internal modules** (`c7dfde32`, `d81d56fd`): made for the handset's RC.
- **stm32ll-lib, ST drivers, CubeIDE** (`74d632c9`, `115f7d3e`, `b1fcc72a` to `fdf2cdc9`, `dade3358`): newer versions, no
  repair in them for us.
- `1cd3d0f9`: no bind of a receiver that cannot encrypt to a ground radio that does. Here every receiver can.

## Boards left out

- Modules inside a handset, made for its RC: mLRS `INTERNAL`; ExpressLRS's flashed through EdgeTX, or listed as internal.
- The Tx modules of ExpressLRS on an ESP32-C3 or S3 (Generic LR2021, CoreWing Sirius): not built yet.

## Could be taken

- ExpressLRS `f34a2adf`: on an LR2021 that goes from 900 MHz to 2.4 GHz, the power of the first may be too high for the
  second and the setting fails. Here the chip is set up again for each band; to be tried on a board.
- `03f4f7df`: a second serial port on a receiver, the Wio-E5 Mini's on its USB plug.

## Found here, also in mLRS

- The version of ArduPilot was compared with `040600` and `040700`, which are octal in C: every ArduPilot 4 passed for 4.7.
- An ESP that gets more data on its serial port than the link carries stops to wait for it, and the link is lost.
