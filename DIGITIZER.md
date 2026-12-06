# The 1987 video digitizer in ZEsarUX

A model of the Sinc-Link / SMUG video digitizer (Eric Michaud, 1987) on port
00h, so the original TS-2068 software, John McMichael's *Videotex* and
*Video 3-D* and Michaud's *Eye By Night*, can be run unmodified with a still
picture standing in for the camera. It is the "legacy mode" of the
[ts2068-video-digitizer](https://github.com/timex-sinclair-projects/ts2068-video-digitizer)
card: see that project's `SPEC.md` (how the software reads the board) and
`HARDWARE.md` section 3 (this virtual board).

TS-2068 only. The code is in `src/machines/timex.c` (search for `digitizer`),
with hooks in `src/operaciones.c` (port 00h) and `src/cores/core_spectrum.c`
(a running t-state clock).

## Turning it on

The board is off unless `DIGITIZER_IMAGE` is set when ZEsarUX starts.

| Variable | Meaning |
|---|---|
| `DIGITIZER_IMAGE` | The picture: an 8-bit binary PGM (`P5`) of any size, or a built-in test picture: `bars`, `ramp`, `vramp`, `checker`. |
| `DIGITIZER_LEVELS` | The threshold ladder. `asc` (default): a higher code is a higher reference, as the published schematic and Videotex expect. `desc`: the order Eye By Night expects. `swap`: the 33K and 6.8K resistors exchanged. |
| `DIGITIZER_BRIGHT` | Brightness offset added to the picture, −255…255 (the old BRIGHT knob). |
| `DIGITIZER_SKIP` | The field after a capture starts that samples the picture's left edge. Default `96`, Videotex's first column. |
| `DIGITIZER_STRETCH` | How far the sample point moves per field, in samples of the 720-sample active line (the STRETCH knob). Default `2.8125`: 256 fields cross the whole line. |
| `DIGITIZER_TOP`, `DIGITIZER_LINES` | The field lines the picture fills. Default `55` and `192`, Videotex's screen rows. |
| `DIGITIZER_STROBE_US` | Width of the line strobe, in µs. Default `11`. |
| `DIGITIZER_LOG=1` | Print each capture start and threshold change. |

With the defaults, a 256 × 192 picture comes through Videotex pixel for pixel.

    DIGITIZER_IMAGE=photo.pgm zesarux --machine TS2068

To make a PGM: `magick photo.jpg -resize 256x192! -colorspace gray -depth 8 photo.pgm`.

## What it does

- **OUT (00h):** bits 0–2 are the threshold code. Bit 3 runs the board's
  column timer; a 0 → 1 change starts a capture at the current field.
- **IN (00h):** bit 0 is the strobe, active low. It is low for the first
  `DIGITIZER_STROBE_US` of every line and for all of lines 0–2 of each field
  (vertical sync). Bit 1 is the sample: 1 when the picture at this line and
  column is brighter than the threshold (paper), 0 when not (ink). The other
  bits read 1.
- **Timing** comes from the emulated t-state count at 3.528 MHz. The virtual
  camera runs NTSC fields of 262 lines × 63.556 µs, free-running and not
  synced to the TS-2068's own video, as a real camera is. The column a field
  samples is `(fields since the capture started − SKIP) × STRETCH`. As on
  the 1987 board, a capture takes one field per screen column, about 6 s.
- Lines and columns outside the picture read as black.

## Checked against the 1989 programs

`re/py/legacy_check.py` in the ts2068-video-digitizer repository runs the
original code from the original binaries in this model and compares every
pixel with its Python models:

- **Videotex:** each of the four capture scans (codes 4 to 7), and the master
  file `cnvt` builds from them, has **0 differences**. Fed a picture made from
  the sample capture JEFF01, the round trip gives back JEFF01 exactly.
- **Eye By Night:** a single scan has **0 differences**, shifted 5 columns
  and 11 lines from Videotex. That shift comes from its own framing constants
  (100 fields, vsync delay 150). The 8-level menu B scan, with both ladder
  orders, also has 0 differences. With the schematic's ladder it comes out
  almost black; reversed, it gives a proper grey ramp. This is the "inverted
  levels" seen in 1987.
