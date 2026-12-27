<p align="center"><img src="tool/src-tauri/icons/128x128@2x.png" width="112" alt="TetherLRS logo"></p>

<h1 align="center">TetherLRS</h1>

A long-range telemetry and data link for drones, planes, rovers, boats and anything else with a serial port, on the radio
hardware people already have: ExpressLRS receivers and modules, and mLRS boards. It is a plain data modem, like a SiK
radio, and any receiver board can be either end of it. It is an independent project, with a radio link and a protocol of its own
([how it works](firmware/HOW_IT_WORKS.md)); whose work it builds on is in the [credits](#credits).

**Status: 2.0 is a release candidate**, on the `release-2.0` branch; 1.0.3 is the stable version. Built for the boards in
[Hardware](#hardware). Read the [disclaimer](#disclaimer-and-responsibility) before you transmit.

## What it does

- **A serial link, both ways**: MAVLink (ArduPilot, PX4, INAV), MSP (INAV) or any data in transparent mode, between
  a ground station program and the flight controller. No RC channels: fly with your usual radio link, TetherLRS
  carries the telemetry, missions and commands.
- **A speed for every distance**: on Auto the link picks it by itself. By hand: Turbo+ and Turbo for a lot of data close by,
  Fast for telemetry with a good signal, Long for distance, XLong for the last bit of it ([which one to
  choose](https://github.com/TetherLRS/TetherLRS/wiki/Parameters#speeds)). On LoRa, FSK and FLRC, with frequency hopping;
  2.4 GHz, 915 MHz (US), 868 MHz, 866 MHz (India) and 433 MHz, on SX1280, SX127x and LR1121 radios.
- **Compressed telemetry**: the radios learn what the messages of MAVLink and MSP look like and send only what is new in
  them, about a third of the bytes, by themselves in every serial mode. While the link is full the last digits of attitude,
  speeds and vibration, which are noise, are rounded too, and still more gets through.
- **The air goes to whoever has data**: the two directions share every cycle by themselves, nothing to set. With data
  one way only it gets up to twice the speed, with data both ways half each.
- **Encryption** (off from the factory): what somebody records, forges or sends again is worth nothing, and the channels
  are drawn with the key, so that nobody else can foresee where the next frame goes.
- **Channels that are taken are left**: where a WiFi, a video link or a jammer sits, the link finds out by itself and
  goes on other channels of the band, within seconds.
- **Two radios, two lanes**: boards with two radios on both ends (true diversity receivers, Gemini modules) run two
  lanes for twice the data, and fall back to the same frame on both while a channel is poor; dual band boards can send
  every frame on 900 MHz and 2.4 GHz at once.
- **Several receivers**: one ground radio serves up to four, each in its own reply slot with its own acknowledgements,
  named, watched and set from the tool. With `Relay` on, one that loses the ground radio is reached through another one.
- **Automatic speed**: the ground radio goes faster while the link has margin to spare and slower before the signal runs
  out, within tenths of a second and without losing the link; LR1121 and LR2021 boards can take a second band into it.
- **Beside other links**: where ExpressLRS, WiFi or others transmit, the link leaves the channels that are taken, tries which
  speed gets most through, and cuts its frames shorter when they keep getting hit.
- **A frequency plan of your own**: a custom region with a centre, a span, listen before talk and a power cap, with
  narrow modes for small slices of a band.
- **MAVLink that fits the link**: flow control through RADIO_STATUS, and optionally the freshest copy of state
  messages first when the link falls behind.
- **A ground radio that looks like a SiK radio**: `+++` and AT commands on the same serial port, NETID as bind phrase,
  so programs that know SiK work with it.
- **Dynamic power** on both radios: each turns its power down while the link is strong and back up at once when it
  weakens. The power you set is the ceiling.
- **EU region**: the 868 MHz and 2.4 GHz rules (listen before talk, on-time limits per channel, power caps) chosen at
  run time, with the same firmware.
- **Downlink off**: the receiver can stay silent; data then goes one way only, from the ground (RTK corrections,
  commands). A receiver can also be silent on its own, so two receivers listen to one ground radio.
- **A second serial output** on the receiver (the serial port's RX pin, or the board's second pad), and **USB as the
  data port** on ESP32-C3 and S3 boards whose USB pins are free.
- **Little to set**: the speed, the use of two radios and what the autopilot is told about the link are automatic from the
  factory; every choice is still there for who needs it.
- **A history of the link**: the ground radio writes down by itself how it was, second by second, and the tool draws it.
- **A channel scan**: the ground radio listens on every channel of its band and the tool shows how busy each one is, and
  which ones the link uses.
- **Both radios updated in one go**, with the ground radio alone on USB: the receiver, or all of them, over the link, on ESP32
  receivers. If something goes wrong on the way they still find each other.
- **A log for when something goes wrong**: both radios remember their last events through a restart, and the tool saves
  them with the settings in one file to send, without the bind phrase and the key.
- **The TetherLRS tool**, for Windows, macOS and Linux or in the browser: it finds the radios, backs them up, flashes
  them without pressing buttons (also through a flight controller's serial passthrough), sets the bind phrase and the
  link key into the image, changes the settings of both radios, and measures the link with a loopback test.

## Hardware

Any ESP receiver ExpressLRS supports can run TetherLRS, as receiver or as ground radio, and so can the mLRS
STM32 boards. Builds come from the ExpressLRS hardware descriptions, so the pins and the power tables are the ones the
manufacturers set.

| | Builds |
|---|---|
| ExpressLRS receivers, ESP8285, ESP32, ESP32-C3, ESP32-S3 | 227 of 230 products |
| ExpressLRS Tx modules, external, ESP32, as ground radio on their USB-C | 53 of 57 products |
| mLRS STM32 receivers and Tx boards: FrSky R9, Matek mR900 and mR24, XRC NOVALINK, Wio-E5, E77, DIY E22/E28/LR2021 | 53 images, and 4 for R9 boards with the ExpressLRS bootloader |

Not supported yet: two ESP8285 PWM receivers and the HappyModel EPW6 (their layouts lack a radio
pin TetherLRS needs), the Tx modules on an ESP32-C3 or S3 (CoreWing Sirius, the generic LR2021 ones) and the DIY BLE
joystick (no radio). Modules inside a
radio (TX16S, Zorro, Boxer and alike) are left out on purpose: they talk only to their radio.

A Tx module runs as a ground radio on its USB-C port: the data, and the CLI after `+++`. Its fan turns on from
250 mW; its WiFi backpack and radio bay pins are not used. USB alone may not power the higher levels: power the module
the way its maker says.

A module with a screen shows the link and what the autopilot tells; its joystick moves through the pages (up and down) and the
menus (left and right), and changes settings. The pages: **Link** (RSSI and LQ both ways, power), **Autopilot** (from its
MAVLink: which one, armed, battery, GPS, height, speed, how fresh the telemetry is), **Session** (time on the
link, links lost, data sent and received), **Radio** (mode, power, diversity), **Data** (antennas, bytes per second
both ways), **About** (names and versions); then the Common, Tx and Rx settings and the actions (store, bind). Screens
on I2C and SPI and the 80x160 TFT are supported; a screen without a joystick shows the pages in turn. On some modules (HappyModel ES24 and ES900, BETAFPV Micro, NamimnoRC OLED,
QuadKopters, AXIS Thor) the WiFi backpack sits on the same serial lines as the USB-C, as mLRS also has it on the BETAFPV
Micro 1W.

## Getting started

1. Get the tool: the desktop app from [Releases](../../releases), or the web app (Chrome or Edge) on this
   repository's GitHub Pages.
2. Connect a radio to the computer: a receiver through a USB serial adapter, a Tx module or a board with USB directly,
   or a receiver already wired to a flight controller, through the flight controller's USB (the tool opens the INAV or
   Betaflight serial passthrough; nothing is saved on the flight controller).
3. On the **Firmware** page: Identify, Back up, choose ground radio (Tx) or receiver (Rx), type a bind phrase
   (six characters, the same on both radios), Flash. Do the other radio the same way.
4. Wire the receiver to a free UART of the flight controller and set that UART to MAVLink telemetry at 115200:
   - INAV: Ports tab, the UART's Telemetry set to MAVLink (in the CLI, function 256), 115200;
   - ArduPilot: `SERIALx_PROTOCOL = 2`, `SERIALx_BAUD = 115`;
   - PX4: `MAV_x_CONFIG` on that port, `SER_TELx_BAUD = 115200`.

   The link carries MAVLink, or any other data, as it is from the start. With an autopilot, set **Rx Ser Link Mode** to
   `mavlinkX`: it tells the autopilot how fast it may send.
5. Plug the ground radio into the computer and connect the ground station program (QGroundControl, Mission
   Planner, Kite, ...) to its serial port, at any of 57600, 115200 and 230400: the radio finds the program's speed from
   what it sends. QGroundControl connects by itself, as to a SiK radio. Tested with INAV and Kite.

The **Device** and **Parameters** pages show the link and change the settings of both radios through the ground
radio. A receiver on its own (no ground radio near) can also be set directly on its serial port.

## Back to ExpressLRS or mLRS

TetherLRS can always be replaced, and the radio put back as it was:

- **ESP radios.** On the Firmware page, Identify and Connect: TetherLRS puts the radio into its ROM bootloader, no
  button needed. Then either
  - **Write a file** with your backup: the radio is back exactly as it was, ExpressLRS binding and settings included;
  - or close the tool and flash ExpressLRS with the ExpressLRS Configurator (flashing method UART) or mLRS with its
    own instructions: the radio waits in its bootloader. Bind it again afterwards.

  If TetherLRS does not start (power cut during a flash), hold the boot button while powering the radio on: the ROM
  bootloader always answers, and the tool or esptool can write again.
- **STM32 boards** go back the way they came to TetherLRS: an ST-Link, or the bootloader they have (the ExpressLRS
  bootloader on R9 boards), with the mLRS or ExpressLRS image.

## Help and feedback

- **Documentation**: the [wiki](https://github.com/TetherLRS/TetherLRS/wiki), from getting started to every parameter.
- **Questions**: [Discussions](https://github.com/TetherLRS/TetherLRS/discussions/categories/q-a).
- **A board tried**, working or not: a [hardware report](https://github.com/TetherLRS/TetherLRS/issues/new?template=hardware-report.yml).
- **A bug**: a [bug report](https://github.com/TetherLRS/TetherLRS/issues/new?template=bug-report.yml).
- **A security problem**: in private, see [SECURITY.md](SECURITY.md).

## Building

Firmware, in `firmware/` ([how it works](firmware/HOW_IT_WORKS.md)):

```
cd firmware
python run_setup.py                # submodules, MAVLink and DroneCAN libraries; needs empy 3.3.4, pexpect, dronecan
pio run -e rx-bayck-ur500          # an ESP build, every env is in platformio*.ini
python tools/build_stm32.py matek  # the STM32 builds with matek in their name, or all; arm-none-eabi-gcc on the PATH
test/run_tests.sh                  # host tests
```

The hardware files of the ExpressLRS receivers and Tx modules are generated from the `firmware/elrs-targets` submodule by
`tools/tetherlrs_gen_elrs.py`; `tools/tetherlrs_tx_envs.py` makes every receiver also a ground radio, and
`tools/tetherlrs_elrs_products.py` tells the tool which build fits which ExpressLRS product. CI checks they are
up to date.

The tool, in `tool/`: `npm ci`, then `npm run tauri dev` (desktop) or `npm run dev` (web), `npx vitest run` (tests).

## Branches

| Branch | What is on it |
|---|---|
| `main` | The latest stable version. Nobody works on it: it follows that version's release branch. |
| `release-1.0` | 1.0.x, corrections only. |
| `release-2.0` | 2.0 and 2.0.x, corrections only. Its release candidates are tagged here. |
| `dev` | What comes after 2.0. |

A correction goes to the release branch it is for, anything new to `dev`. Every release is a tag: to build one, check out
its tag.

## Disclaimer and responsibility

**TetherLRS is experimental software, provided as is, without warranty of any kind** (GNU GPL v3, sections 15 and 16).
You use it, and the hardware you flash with it, entirely at your own risk.

- **Radio regulations are your responsibility.** Where you operate decides which frequencies you may use, with how
  much power (antenna gain included), for how long (duty cycle, listen before talk), with or without a licence (433 MHz
  is an amateur band in many countries), and whether a transmitter may fly. The default region is **Free: no limits
  are applied**. The EU region applies the rules of EN 300 220-2 and EN 300 328 as we understand them; it is not a
  certification and does not make a device compliant. Hardware sold for one market (915 MHz FCC, for example) is not
  necessarily legal in another.
- **Not certified.** A reflashed device is no longer the product its maker had certified.
- **Not for flight control and not safety critical.** TetherLRS carries no RC channels; a link can always fail. Keep
  an independent control link, plan for losing telemetry, and follow your aviation authority's rules.
- **A transmitter can disturb what is beside it.** We have seen aileron servos jitter with a 500 mW receiver antenna
  next to the servo leads. Check every installation on the ground, at the highest power it will use in the air, and
  keep antennas away from servo and sensor wiring.
- **Flashing can leave a device unusable and voids warranties.** Back it up first; the tool does it in one click.
- **Keep away from transmitting antennas**, especially at high power.
- **Not affiliated** with the mLRS project or with ExpressLRS LLC, nor endorsed by them. Product and brand names belong
  to their owners and are used only to say which hardware works.

## Credits

- **[mLRS](https://github.com/olliw42/mLRS)** by OlliW and the mLRS contributors: where TetherLRS began. `firmware/`
  starts from mLRS at commit `1eca7374` (v1.4.05 dev), and the chip and STM32 libraries, the support for its boards, much of
  the MAVLink handling and its short form are still theirs. Thank you.
- **[ExpressLRS](https://github.com/ExpressLRS/ExpressLRS)** and its community: the hardware descriptions in
  [ExpressLRS/targets](https://github.com/ExpressLRS/targets) the builds are generated from, the single-radio antenna
  diversity, and the hardware TetherLRS runs on.
- [fastMAVLink](https://github.com/olliw42/fastmavlink) and [MAVLink](https://mavlink.io), Semtech's radio drivers as
  mLRS uses them, [libcanard](https://github.com/dronecan/libcanard), [Monocypher](https://monocypher.org),
  [NeoPixelBus](https://github.com/Makuna/NeoPixelBus), [esptool-js](https://github.com/espressif/esptool-js),
  [Tauri](https://tauri.app) and [Svelte](https://svelte.dev).

## License

GNU General Public License v3.0, the license of mLRS and ExpressLRS, which TetherLRS derives from: see [LICENSE](LICENSE).
