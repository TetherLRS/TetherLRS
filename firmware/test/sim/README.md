# Link simulation

The real firmware of both ends, built for a PC and joined by simulated radio, so that what needs several receivers, two radios in each, distance or bad luck can be tried without them, again and again and always in the same way. It runs much faster than the real thing: all scenarios take about a minute on 16 processors.

```sh
firmware/test/sim/run.sh                     # all scenarios
firmware/test/sim/run.sh bonded receivers3   # some
SIM_OUT=/tmp/sim firmware/test/sim/run.sh    # keeps the build and a log per scenario
SIM_TRACE=1 /tmp/sim/sim /tmp/sim bonded     # every frame, and what each radio heard of it
SIM_WATCH="8 9.5" /tmp/sim/sim /tmp/sim auto # what each radio does between these seconds
SIM_SEED=57 /tmp/sim/sim /tmp/sim user1      # another random user, or other bad luck in any scenario
```

It needs a 64 bit Linux (WSL will do) with g++ and the submodules in `firmware/src/modules`. The exit status is not 0 when a check fails, and the CI runs it with the unit tests.

## How it works

- `node.cpp` includes `tx_main.cpp` or `rx_main.cpp` as they are. The board is an ESP32 receiver with two SX1280 (`RX_ELRS_GENERIC_2400_TD_PA_ESP32`), or with two LR1121 (`RX_ELRS_GENERIC_LR1121_TD_ESP32`), which can be a ground radio too. A scenario takes the second one with `board_tx` and `board_rx`. The same scenario runs on boards with one radio (`RX_ELRS_GEN_C3_2400_PA_V1_ESP32C3`, `RX_ELRS_GENERIC_C3_LR1121_ESP32C3`) when `@1` is put behind its name, as in `run.sh restart@1`: `with_one_radio` in `sim.cpp` lists those that always do. The others need two radios, or count on how rarely both of them miss a frame.
- `fake/` stands in for the Arduino core. Below it `chip_sx1280.h` and `chip_lr1121.h` play the radio chips at the level of their SPI commands, and `node.cpp` the timers, the interrupts, the watchdog, the storage and the serial port, whose receiver takes each bit at its own speed. How long a chip takes to begin and to end a frame, and the main loop to get there, was measured on boards.
- `world.h` is what is between them: every radio has a clock of its own, the air has distance, noise, other transmitters and collisions, and feeds check that the data at the other end is all there and in order.
- `user1` to `user8` are users who do anything at all, thirty things in a row: settings, stored or not, binds, power switches, receivers out of sight or behind another one, disturbances, radio chips that hang. After some of it everybody has to be there again, with the same settings, and all the data has to arrive. Whoever changes the link should try some hundred seeds of them: they find what nobody thought of.
- `sim.cpp` has the scenarios. A new one is a function and a line in the list at its end. Settings are set by the names the CLI shows.

## What it does not show

- The time the processor takes for heavy work, such as the encryption: only SPI, serial port and waits take time. Whether a slow processor keeps up is seen on the radio.
- Other radio chips, STM32 and ESP8266, the WiFi and Bluetooth modules. The display is there: what goes over its bus is put together again, and `SHOTS=<dir>` keeps the pages as images.
- Real propagation. The ranges it finds are those of the noise and the sensitivity written in it.
