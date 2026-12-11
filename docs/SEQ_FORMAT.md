# MPC1000 .SEQ format, as onethou writes it

There is no public spec for the sequence file. This layout was worked out from
sequences saved by an MPC1000 (the `FunkBG_*.SEQ` files in JOJ0/mpc1k-seq, and
the parser in LA-2500/MPC-600-S). onethou's reader parses those real files
correctly (8 bars, 80.0 bpm, 76 note events; run the tests with
`ONETHOU_SEQ_SAMPLE=path/to/file.SEQ` to check another).

| Offset | Size | Meaning |
|---|---|---|
| 0x0000 | u32 | file size |
| 0x0004 | 16 | `MPC1000 SEQ 4.40` |
| 0x0014 | 8 | flags as the MPC writes them; 0x17 = loop on |
| 0x001C | u16 | bars |
| 0x0020 | u16 | tempo x 10 |
| 0x0030 | (bars+1) x u32 | bar start tick (24 bits) \| 0x60 << 24 |
| 0x0FD0 | 65 x 0x30 | tracks; entry 0 unused, entry n = track n. +0x00 name (16), +0x11 program name (16) |
| 0x1C00 | 16 | marker (FF..) |
| 0x1C10 | 16 each | events: u32 tick, u8 track, u8 0x90, note, velocity, u16 length, 6 x 0 |
| end | 16 | tick 0x7FFFFFFF, then FF |

96 ticks per quarter note. The first event is a tempo record (type 0x81, value 10000).

## Not yet confirmed on hardware

The writer has not been loaded on a real MPC1000 yet. If a generated `.SEQ`
does not load or play, please save an empty 1-bar sequence from the MPC and
compare it, or open an issue with both files.
