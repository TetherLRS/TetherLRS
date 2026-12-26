# Security

## Which versions get corrections

The latest release, and the release candidate of the next version when there is one. Older versions do not: update both
radios with the tool, their settings stay within the same major version.

## Reporting a vulnerability

Please do not open a public issue. Use **[Report a vulnerability](https://github.com/TetherLRS/TetherLRS/security/advisories/new)**
(Security tab of this repository): only the maintainers see it, and the answer comes there.

Useful to have: the version and the board of both radios, what somebody can do with it and from where (over the air, on
the serial port, through a file or the web app), and the steps to see it.

Of interest above all:

- anything received over the air or on a serial port that stops a radio, or changes its settings or firmware;
- a way around the encryption of the link, when it is on;
- the tool: a firmware file or an answer from a radio that makes it do something else than what it shows;
- the files of a release: an image or an app that is not the one GitHub built.

## Known, and not a vulnerability

- **Without encryption, which is off from the factory, the link is open.** The bind phrase tells pairs of radios apart, it
  is not a password: who has the hardware can listen, and send in the name of the other radio, settings included and, from
  2.0 on, the receiver's firmware. Turn the encryption on where that matters: the ground
  radio must be an ESP32 or STM32G4 board, on others the setting is not there. In 1.0 level 1 only hides the data; it
  takes level 2 or 3 to refuse what is false.
- **Any radio link can be jammed.** TetherLRS carries no RC channels: keep an independent control link.
- Who holds a radio in their hands can read its settings and its bind phrase, and write another firmware.
