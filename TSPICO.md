# ZEsarUX with a TS-Pico

This fork of [ZEsarUX](https://github.com/chernandezba/zesarux) emulates a
TS-2068 with a [TS-Pico](https://github.com/timex-sinclair-projects/tspico-firmware-build)
plugged in. The TS-Pico itself isn't emulated here: every access to ports
0Eh/0Fh goes to `pico_host`, which runs the real TS-Pico firmware with its SD
card in a folder on your computer.

What this branch (`tspico-device`) adds to upstream:

- **16K EXROM.** The TS-Pico ROM is 32K: a 16K HOME and a 16K EXROM. A 24K
  stock ROM still loads, as before.
- **The TS-Pico bridge**, version 1 of
  [the bridge spec](https://github.com/timex-sinclair-projects/tspico-firmware-build/blob/main/docs/EMULATOR_BRIDGE.md)
  (`src/operaciones.c`), TS-2068 only.
- **The TS-2068 Megabank**, a 4 MB expansion-bank RAM card, off unless
  `MEGABANK_FILE` or `MEGABANK` is set: see [MEGABANK.md](MEGABANK.md).
- **The 1987 video digitizer** (Sinc-Link/SMUG) on port 00h, fed a still
  picture, off unless `DIGITIZER_IMAGE` is set: see [DIGITIZER.md](DIGITIZER.md).
- **Banked dock cartridges**: PicoCart `.dck` files of up to six banks, and the
  TS-Pico's SRAM dock slots (`tpi:dock`): see [DOCK.md](DOCK.md).

## Running it

1. Start `pico_host`. `pico_host` comes with each [TS-Pico firmware release](https://github.com/timex-sinclair-projects/tspico-firmware-build/releases/latest):
   `pico_host-macos-arm64.zip`, `pico_host-windows-x86_64.zip` or
   `pico_host-linux-x86_64.zip`. Unzip it and run it; it keeps the Pico's flash
   and SD card in `~/TS-Pico-emulator`. (Or run `python3 tools/emu/pico_host.py`
   in a checkout of tspico-firmware-build.)
2. Start this ZEsarUX on the TS-Pico ROM:

       zesarux --machine TS2068 --romfile TSPICO-23.ROM

   (The ROM is in tspico-firmware-build's [`src/rom/`](https://github.com/timex-sinclair-projects/tspico-firmware-build/tree/main/src/rom);
   `TSPICO-23.ROM`, ROM 2.3, at the time of writing. Use the ROM and `pico_host` from
   the same release: firmware 2.3 needs ROM 2.3.)

It finds `pico_host` at `tcp:127.0.0.1:2068`. To use another address, set
`TSPICO_BRIDGE` to `tcp:HOST:PORT` or (not on Windows) `unix:PATH`. Without `pico_host` the
2068 runs as if no TS-Pico were plugged in.

## Building

As upstream: `cd src && ./configure && make`. On macOS, run the binary from
outside `src/`, or it takes `src/` for an app bundle and can't find its ROMs.
