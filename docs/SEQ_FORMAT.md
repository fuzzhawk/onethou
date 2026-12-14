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
| 0x0FD0 | 65 x 0x30 | tracks; entry 0 unused, entry n = track n. +0x00 name (16), +0x11 program name (16), +0x22 program link (0x01 = set, 0xFF = PGM OFF), +0x23 0x01 when the track has events |
| 0x1C00 | 16 | marker (FF..) |
| 0x1C10 | 16 each | events: u32 tick, u8 track, u8 0x90, note, velocity, u16 length, 6 x 0 |
| end | 16 | tick 0x7FFFFFFF, then FF |

96 ticks per quarter note. The first event is a tempo record (type 0x81, value 10000).

## Confirmed on hardware

Generated sequences load and play on a stock-OS MPC1000. The program link byte
(+0x22 in a track entry) was found by comparing a generated sequence with the
same sequence saved back from the MPC: with 0xFF there the MPC shows PGM OFF
even though the program name is written. Inside an `.ALL` memory save each
sequence is the same block, with the sequence name at +0x04 in place of the
version string.
