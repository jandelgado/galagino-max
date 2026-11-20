# Pole Position notes

Machine model after QUALIFIER (aedile/PELLETINO `games/QUALIFIER/core/polepos.c`), checked
against MAME 0.289 (`/usr/bin/mame`), MAME source `namco/polepos.cpp` as reference.

## Check against MAME (2026-11-20)

Shared RAM (Z8002 8000-afff) every 60 frames of the attract run against a MAME Lua
dump of `:sub1` 8000-afff at `frame_done`.

| frames | road | alpha | view | sprite (work RAM) |
|---|---|---|---|---|
| 60-300 (RAM tests, boot) | 100 % | 100 % | 100 % | 99.8-100 % |
| 360-2400 (title, attract demo) | 98.8-100 % | 98.2-100 % | 97.5-100 % | 95-99 % |

The rest differs by sub-frame timing: MAME's `frame_done` is at the vblank (line 240), ours
at line 0, and the custom chips answer at protocol level, not cycle exact.

Found on the way (QUALIFIER behaves differently in each):

- Set `polepos` (World) uses MAME `INPUT_PORTS( poleposa )`: DSWB default 0x74, not 0x6b (the
  Japan layout). The game reads DSWB through the 51xx.
- 51xx switch mode, third byte: 0xff (MAME's MCU program). 0 delays the attract by 1 s.
- 53xx bytes at rest: wheel, 0, 0, 0, DSWA, DSWA, DSWA << 4, DSWA (MAME, DSWA varied).
- 06xx NMI every `64 << (ctrl >> 5)` Z80 cycles, stopped by divider 0 (MAME namco06.cpp),
  checked per Z80 instruction. QUALIFIER: fixed 614 cycles per line.
- A read session restarts the chip's byte index (MAME sessions: 3 bytes from the 51xx, 8 from
  the 53xx). Without it the 51xx index drifts and the game reads DSWB as IN0.
- The 53xx wheel output starts at the wheel position (QUALIFIER: 128, which walks to the
  input one count per read for 60 frames).
- Unmapped reads give 0 on both buses (MAME); QUALIFIER 0xff.

## Video (2026-11-20)

`polepos_video.{h,cpp}`: MAME `polepos_v.cpp` per line (background or road, 64 zoomed sprites,
alpha), cropped to 240 columns (native x 8..247; 256 on DVI). Sprite, road and scroll registers
latched at line 240 before the NVI (`Seqlock`, Arena); alpha and view tile RAM read live.

Assets (romconv `games/polepos.py`) are compressed and unpacked into the Arena.

Check against MAME snapshots (every 60 frames up to 2400): 99.6-99.7 %
equal pixels (97.5 % at frame 600: title timing).
