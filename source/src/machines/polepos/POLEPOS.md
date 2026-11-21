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

## Sound (2026-11-20)

`polepos_sound.{h,cpp}` (board) plus the shared `Namco54` (54xx MCU), mixed in
`polepos::renderAudio()` and clipped to `AUDIO_MAX`:

```
 Z80 83c0-83ff WSG registers ---> WSG, 8 voices (MAME polepos_sound_w layout)
 a200 / a300 engine latches ----> engine: 2 KB sample per volume slot, 3 filters
 06xx cs2 sample number --------> 52xx: pre-MCU sample player, 4 kHz nibbles, HP + LP
 06xx cs3 bytes ----------------> Namco54 (MB8844 + NAMCO54_POLEPOS network)
 latch CLSON: WSG on, off clears the engine latches; IOSEL low holds the 54xx
```

- Levels: MAME full scale 1.0 = 512 on galagino's scale, times MAME's speaker routes (WSG
  0.80, discrete 0.90, engine 0.90 x 0.77). Integer per sample (Q20 volts, Q28 coefficients),
  the 54xx keeps its float band passes.
- `Namco54Network`: polepos_discrete sums the three band passes offset by vRef (no galaga
  mixer, no coupling cap). Galaga and Xevious output bit identical (`test_namco54` hash).
- WSG mono fold: the loudest of the four cabinet speakers per voice. The start music plays one
  voice per speaker (front left only, ...); MAME's (left + right) / 2 left it 4x below the
  beeps. Music RMS 28 -> 109 in the test race, one sample clipped.
- Mix as MAME 0.289 (default 48 kHz), two MAME quirks kept on purpose: the engine filters
  are designed for 48 kHz but run at 24 kHz (corners an octave low), and the 52xx output is
  clamped to [0, 1.5] V (no negative half, against MAME's own comment). With the schematic
  corners the engine's fundamental was 2.6x too weak and the engine got louder in curves;
  with [-2, 1.5] V the voice was 1.7x too loud.
- Level check against MAME (2026-11-20): the same race script on both (coin at frame 400, gas
  from 500, no steering), MAME `-wavwrite` with demo sounds on. RMS MAME / ours per segment, 30
  Hz high pass: 54xx at boot 66, start voice 64, crash 64, steady engine 64, curve 66 (the scale
  rule gives 32767 / 512 = 64). WSG beeps equal too.

## Pole Position II (2026-11-20)

Machine `polepos2` (MAME set `polepos2`, Japan) on the same board: `poleposBoard`
(`polepos_board.{h,cpp}`) holds the emulation, the game classes `polepos` and `polepos2` own the
ROM assets and a `PoleposGame` (mailbox idle PCs, gear word, DIPs, IC25). romconv: both sets go
through `games/polepos.py` `convert()` with their `RomSet`.

Differences to Pole Position:

- IC25 (MAME `polepos2_ic25_r`): a multiplier read at sub1 4000-5fff, with side effects. The
  Z8002 shell sends data reads of a nullptr page to `Bus::readIo` (`poleposBoard::subRead`).
- sub2 ROM 24 KB, 512 alpha and background chars (code bit 8 from tile bit 14, MAME tile info;
  CHACL low keeps 8 bits), 128 big sprites, 32 KB of 52xx voice (4 ROMs, MAME order 11, 13, 12, 14).
- Z80 mailbox poll at 00b5 / 00b8 (Pole Position 00b1 / 00b4, same routine); tick wait 0a5f.
- Gear word 8226 as Pole Position (MAME race: 10 low, 5 high).
- Demo sounds: DSWA bit 1 (Pole Position: DSWB bit 0).

Check against MAME 0.289 (every 60 frames): shared RAM 95-100 %
(sprite work RAM lowest, timing), pixels 99.1-99.7 % over 2400 attract frames.
