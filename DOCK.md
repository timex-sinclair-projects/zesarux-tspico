# Banked dock cartridges in ZEsarUX

Two ways a TS-2068 program can have more than 64 KB in the dock: a PicoCart's
bank register, and the TS-Pico's SRAM dock slots. TS-2068 only. The code is in
`src/machines/timex.c` (from "What is in the dock"), with hooks in
`src/operaciones.c` (writes, and port 0Eh for `tpi:dock`).

## PicoCart banked carts

A `.dck` with blocks for banks 1, 2... straight after the block for bank 0 is a
banked cart, as in the [2068PicoCart](https://github.com/timex-sinclair-projects/2068PicoCart)
firmware's `claude/picocart-dock-banks` branch. Insert it like any cartridge:

    zesarux --machine TS2068 game.dck

- **Up to 6 banks** of 64 KB. A file with more, or with a later bank cut short,
  is refused.
- **Writing `B0h`+*n* to `FFFFh`** in the dock selects bank *n*. That write isn't
  stored. Other values, and banks the file doesn't have, are ordinary writes.
- **Only chunks the file marks as RAM** take writes.
- **Bank 0 is selected when the cart is inserted.** A reset leaves the bank as it
  was, as on the cart.

A one-bank `.dck` with RAM chunks (block types 1 and 3) is now accepted too, with
the same rule for writes and no bank register. A plain one-bank ROM cartridge
works as it always did.

## TS-Pico dock slots

With [`pico_host`](TSPICO.md) connected, `SAVE "tpi:dock" CODE 1,page` puts 64 KB
of a 512 KB SRAM in the dock, starting at 32 KB page `page` (0-14), where it is
RAM in every chunk. ZEsarUX watches for the command on port 0Eh and switches when
the firmware answers OK. Any other setting takes the TS-Pico off the dock and
gives the cartridge back.

## Not modelled

- The TS-Pico's flash dock slots, and `CODE 0` (show or swap the setting).
- Snapshots (`.zsf`) hold only the 64 KB that is in the dock at the time.
- The timing of either device.

## Testing

`tspico/dock_test.py` checks all of this on the stock ROM, with made-up carts and
a stand-in for `pico_host`. It runs in CI:

    python3 tspico/dock_test.py src/zesarux
