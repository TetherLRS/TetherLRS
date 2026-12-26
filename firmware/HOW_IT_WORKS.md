# How TetherLRS works

For whoever reads or changes the firmware. What a user sets is in the
[wiki](https://github.com/TetherLRS/TetherLRS/wiki).

TetherLRS began as [mLRS](https://github.com/olliw42/mLRS) by OlliW: the radio drivers, the hardware layer, the MAVLink
and MSP handling and the principle of the cycle come from there, and the files that do say so in their headers. The
frames, the sharing of the cycle, the acknowledgements, the key exchange, the bonded radios, the several receivers and
the automatic mode are TetherLRS's own. The two do not talk to each other over the air.
What is new in mLRS and the new boards of ExpressLRS are looked at from time to time: [UPSTREAM.md](UPSTREAM.md).

## Where things are

In `src/`, `common/` is on both ends, `tx/` is the ground radio (Tx), `rx/` the receiver (Rx).

| File | What it does |
|---|---|
| `tx/tx_main.cpp`, `rx/rx_main.cpp` | the main loop: what runs when |
| `tx/tx_link.h`, `rx/rx_link.h` | the frames of each end: made, sent, read, opened |
| `tx/tx_connect.h`, `rx/rx_connect.h` | the cycle: who is connected, what the next frame needs |
| `tx/cycle_times.h` | how long the steps of a cycle take: what `timing` prints |
| `tx/tx_slots.h` | the receivers a Tx serves, up to four |
| `common/net.h`, `tx/tx_net.h`, `rx/rx_net.h` | Relay: the receivers pass each other's frames on |
| `tx/tx_commands.h` | the Tx's commands to a receiver and their answers |
| `tx/tx_mode_auto.h`, `common/auto_ladder.h` | Mode = auto: when to go faster or slower |
| `common/link_move.h` | how both ends change the mode or the band without losing the link |
| `tx/channel_watch.h` | the channels others are on, and what takes their place |
| `tx/tx_bond.h`, `common/bond.h` | two radios as two lanes |
| `common/radios.h` | the one or two radios: send, receive, events |
| `common/diversity.h` | the antenna to send with |
| `common/bind.h`, `common/bind_key.h` | the bind: its frames, and the key the two ends agree on |
| `common/sx-drivers/` | the chips: `radio_board.h` is what all of them do the same way, with the pins of radio 1 and 2 |
| `common/frames.h`, `common/frame_types.h` | what is in a frame, and where |
| `common/link_sender.h`, `common/arq.h` | what goes next, and until when it is sent again |
| `common/share.h` | who gets how much of a cycle |
| `common/stream_link.h`, `common/stream_coder.h`, `common/stream_model.h` | compression: beside the link, the coder, its guess of the next byte |
| `common/link_messages.h`, `common/msp.h` | the messages of the MAVLink and MSP modes, whole and checked |
| `rx/flow_control.h` | how much the autopilot may send |
| `common/serial_ports.h` | the serial ports behind one interface, and which has the data and which the command line |
| `common/hal/stm32-start.h`, `common/hal/stm32-conf/` | the start of an STM32: its clocks, ST's settings, the memory; the boards are listed in `tools/build_stm32.py` |
| `common/hal/stm32-uart.h` | an STM32's data ports, whose bytes the DMA carries |
| `common/port_hold.h` | a serial port slower than the link |
| `common/crypto.h` | the keys and the sealing of a frame |
| `common/hot_code.h` | what an ESP32-C3 runs from its RAM, to have a frame ready in time |
| `common/modes.h` | the modes: their cycle, and their radio setting and sensitivity on each band |
| `common/hardware.h` | what a board runs: its radios, bands and modes, and the options its settings have |
| `common/fhss.h` | the channels of the bands, and the hop sequence of each radio |
| `common/regulatory.h` | what a region allows on a channel: listening first, time on air |
| `common/params.h` | the parameters: names, options, which of them the board has; for the command line, the display and MAVLink |
| `common/setup.h` | their defaults, how they are kept, and what takes the place of a value the board has not |
| `common/cli_base.h`, `tx/cli.h`, `rx/rx_cli.h` | the command line: what both ends share, and the commands of each |
| `common/setup_storage.h` | the setup in the flash, whole also when the power goes while it is written |
| `common/safe_start.h` | a radio that hangs or crashes starts again, and with the serial defaults if that does not help |
| `common/config.h` | what the link is set up to from the parameters |
| `common/link_stats.h` | LQ, RSSI, bytes per second |
| `common/event_log.h` | what happened lately, kept through a restart: what `log` prints |
| `tx/tasks.h` | what the command line, the display and MAVLink ask the main loop for |
| `tx/display.h`, `tx/picture.h`, `common/hal/display_bus.h` | the display: its pages, the dots, the way to it |
| `tx/wireless_module.h` | the WiFi or Bluetooth module on the second serial port |
| `rx/dronecan_port.h` | the receiver's CAN port |
| `rx/powerup.h` | STM32: short power-ups that start a bind |
| `common/hal/timer.h`, `rx/rxclock.h`, `common/hal/esp-rxclock.h` | the millisecond tick, and the clock a receiver works by |

`test/` has the tests that run on a computer; `test/test_link_cycle.cpp` runs both ends' sharing and acknowledgements
against each other with frames lost at random, and `test/test_setup.cpp` puts anything at all into the parameters of
every kind of board.

## The cycle

The Tx sends in every cycle, whoever hears it. The receiver answers right after. Both then hop to the next channel.

```
 tick        +0.75 ms                                                        tick
  |  prepare  |  Tx frame  | 0.5 ms |  Rx answer  |                            |  prepare
  |___________|############|________|=============|____________________________|_________
  Tx: the cycle's clock    Rx: the frame's end sets its clock
```

- The Tx's frame leaves at the same time of every cycle: the last millisecond before a tick is kept free of long work
  (`cycle_guard`), and what takes a varying time is done in the first 0.75 ms.
- The receiver has no clock of its own to trust: the end of each frame, taken in the radio's interrupt, sets it
  (`rxclock`). It answers `RX_ANSWER_US` later. When no frame came it answers `RX_LATE_US` after that time, because the
  Tx may still hear it.
- What can be done before its time is. Each end makes its frame and loads it into the radio beforehand, so that at the
  right moment the radio only has to be told. The key stream of the next frames is made while the radio sends or listens
  (`tCrypto::Ahead()`), which leaves the MAC when a frame comes. A radio that has to listen to the channel first would
  lose what is loaded, so there it is loaded after that.
- Data is handled between one frame and the next, never while a radio waits to be read.

`timing` on the ground radio's command line prints how long the steps took at most, the receiver's answer too: a period
can only be as short as the slowest board allows.

With several receivers the cycle grows by a slot for each one beyond the first, and they answer one after the other. Of the
bands, modes and regions the Tx offers only what every connected receiver told it can take (`receivers_can()`).

## A frame

```
 sync word | status | (length) | (cycle) | (link header) | (MAC) | data | CRC
     2          5         1          3            1         0 to 16          2      bytes
```

The status has the payload's number, the ack, the signal at the sender's end, and for the Tx a byte of the cycle's
number, for the receiver how much it has left to send. The length byte is only in *Long 7x*, whose frames are all equally
long; the rest of the cycle's number only with several receivers and Privacy; the link header only with several receivers
or bonded radios, with 3 bytes of `Relay` in front of it; the MAC depends on Privacy. A frame is as long as its data. A bit of the status says that the data is
compressed, or in a frame without any that the sender could read it.

## Relay

With several receivers and `Relay = auto`, one that does not hear the ground radio is reached through another one. All of
them are on one channel for the whole cycle, so each hears the answers of the others, and says in its own how well.

- The ground radio counts for each receiver how often a cycle goes well both ways without help. Below 45 % the receiver gets
  help in every other cycle, above 70 % it is on its own again (`tx/tx_net.h`).
- A cycle with help: the ground radio's frame, the same frame again from the receiver in between, the hidden one's answer,
  and that answer again, in this cycle or in the next one where the receivers are only two. The plan, who has which turn, is
  in every frame of the ground radio (`common/net.h`, `rx/rx_net.h`).
- The one in between is the receiver whose weaker side is the strongest: as the ground radio hears it, and as it and the
  hidden one hear each other. When it brings nothing the next best one has a try.
- A frame is passed on as it is, sealed with the keys of the two it is between: who passes it on cannot read or change it,
  and with Privacy a wrong one is refused as any other.
- A receiver without a link listens to the answers of the others too, and finds the cycle by them; the ground radio calls it
  through each of them in turn.

A cycle in which a receiver has no turn does not count in the LQ the ground radio shows for it.

The 3 bytes of each frame are its price. A receiver knows them from its settings, so all of a network have the same `Relay` and `Rx Count`;
two ends that differ in one of them do not hear each other, as with another `Privacy` or `Region`.
In the EU region on 868 MHz it stays off: the time on air is counted per channel, and all the turns of a cycle are on one.

## Who gets the air

A cycle has room for 182 bytes, 220 to 254 in the fastest modes, the two frames together. What the Tx does not use is the receiver's, since
its answer follows at once. Every answer says how much the receiver has left, and the Tx's next frame leaves room for it.
With data on both sides each gets half; with data on one side only, that side gets nearly all of it. While the receiver has
data now and then, 32 bytes stay free for it even when it has said that nothing is left: a short answer goes out at once and
not a cycle later. `common/share.h` has
the rules for when frames are lost: the receiver must never talk over a frame that is still on its way.

The cycle is not shared, and each end has its half, with several receivers, bonded radios, dual band, *Long 7x*, and in
the EU below 1 GHz.

## Nothing twice, nothing missing

Each payload has a number from 0 to 7. It goes out again in every cycle until the other end's ack names it. In transparent
mode it goes until it arrives or the link is lost, as in every mode when it is compressed; where several receivers wait for
one another it is given up after 9 times. MAVLink and MSP get old, so theirs, not compressed, are given up after 2 to 4.

A frame with no data has no number and is not sent again. An end that starts again counts from 0; where the other one did
not notice, it leaves out the number that this end would take for the last one. A receiver that starts again also sends its
version and settings until they have arrived: the ground radio would go on with the old ones.

The command that stores the settings carries them, and goes until each receiver that was connected when it was asked for has
it, for two seconds and 24 cycles at most, also when one of them is not heard for a moment: the ground radio starts over after it,
and a receiver that missed it would be left with the old ones. A receiver that has it stores and starts over four cycles
after it came for the last time, so that the Tx hears of it. Until the store is over a bind, a reload or another
configuration waits, and a change of a setting or a scan is refused.

## Compression

With data both ways allowed, what goes over the air is compressed in every serial mode. Of real
telemetry 31 to 36 % is left, of what a ground station sends 6 to 10 %; data that has nothing to guess, such as encrypted
or already compressed data, stays as long as it was.

Both ends keep the same guess of the next byte (`common/stream_model.h`): what stood at this place of the last message of
this kind, for the messages of MAVLink and MSP, whose headers, lengths and checksums it knows; what followed the last two
bytes for anything else. The coder (`common/stream_coder.h`) spends the fewer bits the better the guess was, a fraction of
one when it is sure. Where a message's byte did change it writes how far it is from the guess, which costs the less the more
the change is like the last one of that place. The guess learns from every byte, so both ends have to see the same bytes:
compressed payloads go until they arrive, in every mode. A check byte every 1024 bytes tells an end that has lost step, by a spoiled frame that got past
its CRC, and it asks for a start. An end that was switched on again asks with its own first payload.
The start goes after what is made already, as the end that asks may have got the one before in the meantime. When only one end
loses the link the stream goes on where it was, as the other one still holds the payload that did not arrive.

Nothing is agreed on. An end sends its data as it is until a frame of the other one says that it can read compressed data, so
boards without the 10 kB of RAM it takes work with the others. The coder runs in the main loop's spare time, 40 us at a
time (`common/stream_link.h`): an ESP32-C3 needs 3.3 us per byte that goes out and 5.1 per byte that comes in, an ESP8285
4.6 and 6.3, 8 to 15 % of its time for a full port at 230400. It keeps only two cycles' data ahead, since what waits before it can still be replaced by a newer message.

With several receivers only what comes from them is compressed, each one's in a stream of its own. What goes to them is one
payload for all, given up when one of them does not get it, and a stream may miss none. As there is no stream to them that
could ask for theirs, the Tx asks a receiver with a command (`FRAME_CMD_START_STREAM`) when it has told that it compresses,
and again when its stream makes no sense. A Tx needs 5 kB more for each, so only one with an ESP32 or an STM32WL, G473 or G491
does it.

The two directions have tables of their own: what a vehicle sends has more kinds of messages, and longer ones, than what it
is sent.

With *Rx Mav Round* on auto, as it is from the factory, the receiver also rounds the floats of 17 MAVLink messages to 12 bits
(`common/stream_round.h`), while more than two cycles' data waits and for two seconds after: their last digits are noise, and
most of what is left of compressed telemetry. 23 to 27 % is left then. It is the one thing that changes the data, in
transparent mode too; with off everything comes out as it went in.

In the MAVLink and MSP modes the messages go in their usual form when the stream is compressed, which leaves less of them
than of the short form of MAVLink, mavlinkX; that one stays for what goes to several receivers and for boards that do not compress
(`common/link_messages.h`). The autopilot's flow control counts with what the link has carried lately, not with its bytes.

`test/test_stream_coder.cpp` has the coder on telemetry, on noise and on broken frames, `test/test_stream_round.cpp` the
rounding, the simulation's `compressed`, `compressed_of`, `rounded` and `messages...` the whole of it.

## Keys

With Privacy off everything is in plain text and only the bind phrase keeps links apart. With a level set:

1. The static key comes from the bind phrase, the link key when there is one, and the key the two ends agreed on at the
   bind: each sends the public half of a secret (X25519), and who records both halves cannot work out the key.
2. The Tx sends a STARTUP, sealed with the static key: the session's keys, one for each direction, and the number of the
   cycle. That number and the header count for the seal too, so nobody can send it for another cycle.
3. A receiver takes them only if the STARTUP names the random number the receiver sent last (HELLO). So a STARTUP
   recorded earlier is worth nothing: the receiver goes along with it and asks, but sends nothing else, and without an
   answer it is back soon on the channels of the Tx it had. A session that did not answer twice is not asked for a while.
   A link that is well asks nobody.
   With several receivers each hears the STARTUPs of the others as well, and can check them: they say that this is its Tx
   and which cycle it is, so it hops along and asks for its own keys at once.
4. The cycle's number is the nonce of its frames: both ends know it, so it costs no bytes. No end seals or opens two
   frames of one cycle, so a recorded one is worth nothing either. Nor is one that somebody held back while they jammed
   the link: for some seconds after a loss the receiver's own clock tells that it is late. The clock may also be the one that
   is wrong, so the receiver then asks for new keys, which only the Tx of now can give.
5. The channels of a session are drawn with the key, see below.

A bind has a channel of its own and the lowest power, in Long (`common/bind.h`). Both ends send one frame each again and
again: the Tx its settings and its half of the key, by turns with the link's key sealed for this receiver, the receiver
what it is and its half. The receiver that has everything says so for six cycles, stores and starts over; the Tx does when
it hears that, or when everything went out, and eight frames after its last answer had none: with the EU's 10 % of
the time each end sends only every 0.85 s, and one lost answer ends the link of a bind. A receiver goes round its bands, and
stays for five more seconds on the one where it heard the Tx. The receiver also tells the modes it can run
with the Tx's settings: a Tx in one the receiver does not have goes on to the next slower one both have, unless other
receivers are connected in it.

There is no link without a key from a bind or a link key, as one made from the phrase alone could be guessed. Two radios that
never bound still link while Privacy is off, so the receiver tells with its settings which key it has (a tag of one
byte), and the Tx refuses to turn Privacy on for a receiver that is connected and has another one or none.

The levels are *signed* (the data can be read, but nobody can forge or change it, as bands ask where encryption is not
allowed), *light*, *strong* and *max*: encrypted, with 4, 8 or 16 bytes to prove who sent it. *Signed* has 8.

With the Tx's Downlink off nobody can ask. There the Tx counts its sessions and stores the number, and a receiver takes
only a newer one than it had; the bind tells it where the count is, so after a factory reset of the Tx the receivers have
to be bound again. This is weaker than the exchange: a receiver that has just been switched on takes the last session it
knew once more, until it hears the Tx. The STARTUPs go out in every round on two channels drawn with the key, and once in
16 cycles anywhere; a receiver without a link waits on those two every other time.

The simulation attacks all of this: `recorded`, `replays...`, `old_keys`, `old_session`, `old_one_way`, `held_back`, `forged`,
`stranger`, `short_commands`. `no_key` turns Privacy on without one.

The details are at the top of `common/crypto.h` and `common/bind_key.h`.

## Connecting

A receiver without a link listens on one channel until the Tx has surely been there, then on the next. When a frame comes
it hops along and counts the frames. It is connected after enough of them, with the session's keys.

The cycles have numbers, and the number decides the channel. Every Tx frame tells its low byte, a STARTUP all of it.
That is needed because a strong frame is also heard on a channel beside its own: a receiver that took it for the right one
would hop along one step off, connected, but with a poor LQ that never gets better.

The link is lost when nothing came for 1.25 s. The receiver then goes on along the channels where the Tx should be, by
turns with waiting on one: after a gap it is back with the first frame that arrives, and a Tx that started again is found
as well.

What is no frame of the Tx's does nothing to the link: the radio listens on, and the true one may still come. A link that
is well also knows when the next is due. A true frame that somebody held back and sent again a few milliseconds late would
take the receiver's clock along, so it is refused, and so is a Tx's own when its loop stood still: that one is not sent.

A receiver whose processor stood still for some milliseconds, as while a flash is erased, works out from the clock how many
hops went by and is on the right one again. Where the first frame it hears told it already, it does not count them twice.
It sends no answer for the frames it missed.

A radio chip that no longer answers is reset and set up again within a quarter of a second, and the link goes on
(`radios_unstick()`). Nothing in the main loop waits for a chip without a limit. A chip that started over by itself, as when
its supply dropped for a moment, answers but has lost its settings: it is asked ten times a second for one of them
(`Look()`), and set up again in the same way.

## Channels

Frequencies are in kHz everywhere; the register value of the chip is worked out when it is tuned. A band is a row of
`fhss_band[]`: where it starts, the distance of the channels, their number, and the one a bind uses, which no link does.
The bind phrase draws the hop sequence from it: no channel twice in a round, none beside the one before it. Ortho takes
one channel in three, and the last character of the phrase a WiFi channel to leave out. A region's plan or a custom one
takes the place of the band's channels, and all of its own are in every round; a custom one leaves out the speeds whose
signal is wider than it.

With Privacy on the key draws the channels, and a new order of them for every round (`common/fhss.h`): who does not have it
cannot know where the next frame goes, not even after listening for hours. In the EU below 1 GHz a channel stays in its
third of the round, so that it rests as long as the rules want.

Channels that somebody else is on are given up for others (`tx/channel_watch.h`). Each answer says whether the Tx's frame
of that cycle arrived, so the ground radio knows for every channel how much gets lost, both ways. It weighs a channel's
last eight rounds, together with those of the channels close by, as a WiFi or a video link covers many at once, against
what all the others lose in the same time: two rounds, about a second, are enough where all of it is lost. The channel gets
a spare one in its place, as far as possible from the bad ones, and may come back when it has rested for two minutes. The
receivers are told with a command, and the ground radio changes when they have acked it. No step of this has to be exact:
where the two ends differ for a while the channel was bad anyway, and at most half of the places ever change, so two ends
that know nothing of each other still meet. A signal that is weak loses frames on all channels, and nothing changes. There
is nothing to spare in the EU's plans below 1 GHz, at 433 MHz, in India and in a plan of one's own.

## Mode = auto

The ground radio chooses (`common/auto_ladder.h`). It has the signal and the losses of both ends for every cycle, and judges a
block of about 0.1 s at a time. A weak signal is known for sure and answered at once; so is one that has margin for a faster
mode. Frames lost with a good signal say that somebody else transmits, but not what helps: longer symbols, shorter frames or
another band. So it tries: half a second in the new mode, held against what the one before brought, and back if that was more.
After a try for nothing the next one waits twice as long, up to 64 s; but as soon as hardly a frame was lost for twice as
long as before that try, the others have gone, and it tries at once.

A change is a plan for a cycle (`common/link_move.h`). The Tx sends it as a command, the receiver acks, and at the end of the
cycle before it both set up their radios. The link's clock (`common/fhss.h`) gives the number of the cycle and the channel in
every mode, so an end is on the right one whatever the other did. What can go wrong is that one end changed and the other
did not, or that nothing passes in the new mode. For both, an end that hears nothing goes back to the mode before after four
cycles, and to the meeting point if it is silent there too, before the link counts as lost. Without a link the meeting point,
the mode that reaches furthest and the fastest one that worked take turns, by the clock as well, each for twenty of its frames
and three seconds at least. An end that knows no fastest one, or whose chip has not the mode that reaches furthest, waits that
turn out at the meeting point, or the two would not be in step. A receiver takes them also
while it hears the Tx, as long as the Tx says that it hears nothing: beside another transmitter its answers may get through
in one of these modes and never in the other. But either end leaves by the clock only after three cycles without a frame
of the other one: that one may have the link by then, and stay.

## Beside others

Four things, each for a case the others do not help in:

- channels that others sit on are left, see *Channels*;
- Mode = auto finds the mode that gets most through;
- a payload the other end missed three times is cut in two, the next ones are as short, and grow again with each that
  arrives (`common/link_sender.h`). A transmitter that is on the air every few milliseconds hits every long frame, never every
  short one. The cut is only made when the answer said "not arrived": an end that heard no answer cannot know, and the other
  one may hold the whole payload already;
- two lanes become one frame on both radios while one of them is poor (`tx/tx_bond.h`).

The simulation has other links in it (`test/sim/world.h`, scenarios `elrs`, `crowd` and `wifi`): they hop, send and answer as
theirs do, reach each end with a loss of their own, and what is left of them on other channels comes from the blocking figures of the
SX1280's data sheet. It counts their losses as well.

## The log

Each radio keeps its last 30 events (`common/event_log.h`): starts and why, links up and lost, changes of mode, a serial
port that was full, errors of the radio chip. They lie in memory a restart leaves alone, so what came before a hang can be
read after it. `log` prints them, `log rx` asks the receiver for its own over the air, and the tool puts both into the
file of a report. A new event is a value of `EVENT_ENUM` and its text in `common/event_log.h`; the phrase, the
key and the data never go into it.

## The link's history

The ground radio writes 16 bytes a second into the part of the flash that the boards with an ESP32 or an ESP8266 do not
use (`tx/link_history.h`): signal and link quality both ways, the longest time without a frame, power, data, and between
them the log's events. It comes in sessions: one begins with a link that
holds for ten seconds and ends a minute after it is lost. What was done meanwhile the radio cannot tell.

The flash is a ring of sectors, each with a head that has a checksum, a counter and the session's number; a power cut in
the middle of a write spoils one record at most. Writing takes a fraction of a millisecond and is done in the cycle's pause.
Erasing stops the processor for 50 ms and more, so half of the ring is erased ahead, one sector at a time, only while no
receiver answers: the other half holds at least the last 12 hours with a link on an ESP32, and 4 on an ESP8285, which has less
room and writes every other second. An update of an ESP8285 needs that room for a moment and leaves only a part of it.

## The channel scan

`scan` stops the link, and the ground radio's own receiver listens for 4 ms on each channel of the band, round after round
(`tx/tx_scan.h`). Every third of a second it prints the loudest it heard on each one. It begins when the receiver has given
the link up, whose answers would show otherwise, and ends after a minute if nobody ends it before.

## A new firmware for the receiver, over the link

`update rx` turns the ground radio's CLI into a pipe for the tool's frames (`common/update_frames.h`); the data of the link
goes on beside them. The receiver writes the image into the application slot it does not run (`rx/rx_update.h`), so only the
ESP32 family can. Each of its answers names the byte it waits for, and the tool sends on from there: whatever is lost goes
again, and a transfer goes on after the link was away.

The end of the transfer only makes the receiver check that the image is whole, for this board and of the same major version;
another frame starts it. So the tool can give it to several receivers, which all start it at once, and then write the ground
radio by cable (`tool/src/lib/firmware/pair.svelte.ts`). A new firmware that does not start at all gives way to the one before.

Until one of them hears the ground radio, the new one and the one before take turns, a minute each, and the one that does
stays. So it does not matter which of the two the ground radio can talk to in the end, if its own update went wrong or the power
went in between. The names of the two are stored next to the settings: a third one, which came by cable, ends it.
The receiver does not know what it is used for just then: that nobody needs the link is up to who presses the button.

## Parameters and the command line

A parameter is a row of the lists in `common/params.h`: its place in the setup, its kind, its names, its options and the mask
that says which of them the board has. The command line, the receiver's own one, the display and MAVLink all go through
`tParams`, so a new row is everywhere at once; `test/test_params.cpp` checks the table.

A command of the ground radio is a row of `commands[]` in `tx/cli.h`: its name, what it takes, the function, and its line of
`help`. An answer longer than the port's queue is printed in parts, one per cycle, so no answer stops the link. The tool
reads the answers (`cli-parse.ts`), so their form does not change. The simulation's `commands` types them all, right and
wrong, with a link that is busy.

## A new mode, band or chip

A mode is a value of `MODE_ENUM` and a row of `mode_table[]`: its cycle, its longest frames, and on each band the modem,
rate, bandwidth and sensitivity, which the drivers, the airtime and Mode = Auto all take from there. The masks of
`common/hardware.h` say which chips run it, `common/params.h` and `mode_str_to_strbuf()` how it is called; the tool
has its name in `cli-parse.ts` and its data rate in `param-meta.ts`. `test/test_airtime.cpp` tells whether two frames fit
the cycle.

A band is a value of `SETUP_FREQUENCY_BAND_ENUM` and a row of `fhss_band[]`, with its number of hops in `fhss_num()`, its
frequency in `band_mhz()`, and a name.

A chip is a class on the library with its commands, as `Sx128xDriver`: what to do after a reset, its whole configuration
from a `tSxGlobalConfig`, a frame in and out. SPI, pins, reset and start are `tRadio`'s, in `common/sx-drivers/radio_board.h`.
Then it needs its frequency register in `common/fhss.h` and its modes and bands in `common/hardware.h`.

## Two radios

`Config.ReceiveUseAntenna1/2` and `Config.TransmitUseAntenna1/2` say which radios are used, `Config.IsDualBand`,
`Config.TransmitBoth` and `Config.Lanes` how. `Config.Bonded` says that the frames have what two lanes need: Mode = auto keeps
that also in a band without lanes (868 MHz in the EU), where what lane B had left still has to go and to be acked.

| | Radio 1 and radio 2 |
|---|---|
| Diversity | same channel; both receive, the better copy counts, and the one that hears better sends |
| Redundant | the same frame out of both, each on a channel of its own |
| Bonded | two frames, one per lane; one frame on both while a lane is poor (`tx/tx_bond.h`) |
| Dual band | the same frame out of both, one below 1 GHz and one on 2.4 GHz: boards with a chip for each band, or two chips that run both (LR1121, LR2021) |

On one band both hop sequences are set up equally, and the second trails by half the hops when both radios send.

A bind on a dual band begins on both bands. The receiver tells what it runs (`radio_bands`), and where it has only one of the two both
ends go to that one (`band_with()`). The simulation's `dual_band` and `dual_band_single` have all of it.

The two radios of many boards share one SPI bus. So their interrupts only leave a mark, and the main loop reads them, one
after the other (`radios_read()`). What the chip's flags mean becomes an event, the same for every chip.

## Serial ports of the Tx

`Tx Ser Port` chooses where the data goes; the CLI gets the other one.

| Tx Ser Port | Data | CLI |
|---|---|---|
| serial | UART B | the com port |
| serial2 | UART D | the com port |
| wbridge | UART D, to the WiFi or Bluetooth module | the com port |
| com | the com port | UART B |
| usb | native USB | UART B |

The com port is UART C, or the USB on boards that have it there. Boards with one port only (every ESP receiver used as a
Tx) carry both on it: `+++` opens the CLI, as on a SiK radio (`common/serial_escape.h`). `tSerialPorts::Init()` in
`common/common.h` does the assignment.

With `Tx Ser Baudrate` = auto the data's port finds the speed of the program on it (`common/serial_auto.h`): 57600, 115200
or 230400. Read at another speed, bytes lack their stop bit, which the UART reports; so it looks at no data and works with
any. Two milliseconds with such a byte and it tries the next speed, 64 whole bytes and it keeps the one it has. `+++` can
look whole at every speed, so the tool sends 64 bytes that never do first (`SPEED_CALL` in `tool/src/lib/device/tx.ts`).
460800 and 921600 are not looked for: data that much faster than the port can look whole, or as nothing at all.
`test/test_serial_auto.cpp` has it on a line made bit by bit, the simulation's `serial` with both radios.

An ESP's port has a queue of its own in front of the hardware, emptied each millisecond (`modules/esp-lib/`): a write
never waits, since a main loop that waits misses its frames.

A port can be slower than the link, on either end. In transparent mode each frame says whether the port's queue has room for
what the next cycle may bring (`common/port_hold.h`); if not, the other end keeps its new data in its own queue, and
goes on with what is under way, commands included. A burst as long as both queues together arrives whole. When a port
takes nothing for half a second nobody reads it, and nothing waits for it. The MAVLink and MSP modes do the same while the
data is compressed, a message at a time; else they have RADIO_STATUS for this.

A receiver's CAN port (`rx/dronecan_port.h`) carries the serial data in the messages of DroneCAN's tunnel, as ArduPilot
has it. A message has up to 120 bytes, 19 frames on a classic bus; the next is made when the last frame of the one before
is out, so what comes meanwhile goes together and libcanard's memory never runs short. `test/test_dronecan_port.cpp` has it
with the real libcanard on a bus that takes the time of a real one; it needs the generated messages.

## The display and the wireless module

Nothing in the main loop waits for either of them.

A page of the display is drawn whole, in memory, in a fraction of a millisecond. What takes time is to send it: 1 kB on I2C is
25 ms, longer than some cycles. So only the rows that became others go, by DMA on STM32, by a task on the other core on ESP32.
A display that comes off is set up again when it is back. `test/test_display.cpp` draws the pages and has the way to it.

The wireless module is told at power up what the settings say, one AT command at a time, while the link already looks for the
receiver. Until that is over the port is the module's: what it answers is no data, and data would be a command to it.
`test/test_wireless_module.cpp` has modules that listen at another speed, that are not there, and that do not answer.
