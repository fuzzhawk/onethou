# MPC1000 .PGM format

onethou follows Stephen Norum's documentation of PGM version 1.00
(https://mybunnyhug.org/fileformats/pgm/), with two notes:

- Sample and pad offsets in that page are relative to the end of the 24-byte
  header (pad p starts at 0x18 + p x 0xA4).
- Range lower comes before range upper (0x12, 0x13), as the table says; the
  Python struct listing on that page has them swapped.

Pad MIDI notes are stored as a full byte, so onethou can write any note 0-127,
including notes below the 35-98 that the MPC's own NOTE ASSIGN screen offers
(useful for driving an Elektron Analog Rytm and similar gear).
