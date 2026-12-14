# Live loops: playing song sections with TRACK MUTE (stock MPC1000 OS)

The **LIVE LOOPS** tab exports up to 16 loops as one program and one sequence:

| Loop in onethou | Pad    | Sequencer track |
|-----------------|--------|-----------------|
| 1               | A01    | 1               |
| 2               | A02    | 2               |
| ...             | ...    | ...             |
| 16              | A16    | 16              |

Every track retriggers its loop at the start of each pass, and the sequence
loops forever. All tracks run all the time; you choose what is heard by muting
and unmuting tracks. The MPC's **TRACK MUTE** mode turns pads 1-16 into on/off
switches for tracks 1-16, so the pad you'd hit to play loop 3 is also the pad
that mutes it.

## In onethou

1. Open the **LIVE LOOPS** tab. Drop loops onto it, double-click them in the
   browser, or use **Add loop...**. Each is analysed for tempo and length.
2. Check the song **BPM** (taken from loop 1 at first) and each loop's
   **BARS**. The **SPEED** column says how much a loop is sped up or slowed down
   to fit exactly; anything over 3% is shown in orange because the pitch moves
   with it. Loops of different lengths are fine: the sequence is made long
   enough that all of them come round evenly (a 2-bar and a 3-bar loop make a
   6-bar sequence).
3. **Play mix** plays everything in sync, and the pad grid works like TRACK
   MUTE on the MPC: click a pad to mute or unmute it. Use it to try sections.
4. Order matters: put the loops you switch most on the pads you can reach
   easiest. Use the ^ / v buttons to move them.
5. **Export live set...** writes a folder with `NAME.PGM`, `NAME.SEQ` and one
   WAV per loop. Copy the whole folder to the CF card.

## One-shots for finger drumming

The same program can hold drum hits to play by hand over the loops.

1. Build the pads in **KIT BUILDER** as usual (trim, tune, filters, mute
   groups, layers...).
2. Select a pad and press **Send to live** (next to Play and Clear pad). It is
   copied into the live set on the same pad if that pad is free, otherwise on
   the first free pad from B01 on.
3. In **LIVE LOOPS**, the one-shot list under the loops shows each one's pad.
   Pick any pad that a loop doesn't use; clashes are shown in red. Changes made
   in the Kit tab afterwards are not copied over: send the pad again.

Names are shortened to fit the MPC: 16 characters for samples, programs and
sequences, and 7 for track names (like the MPC's own "Track01"). The loop list
shows each loop's track name.

On the MPC, one-shots play like any pad, but **only outside TRACK MUTE**: in
TRACK MUTE, pads 1-16 mute tracks instead of playing. Press **MAIN** to drum
and **TRACK MUTE** to switch loops; the sequence keeps playing either way. If
the one-shots are on bank B-D, press that **BANK** button first; bank A pads
that hold loops would retrigger a loop if hit in MAIN.

## On the MPC1000 (stock Akai OS), step by step

### 1. Load the program (this loads the loops too)

1. Press **MODE**, then the pad labelled **LOAD**.
2. Use **CURSOR** and the **DATA wheel** to open the folder you copied, then
   select `NAME.PGM`.
3. Press the function key for **LOAD** (or **DO IT**). When the MPC asks about
   the samples, choose to load them as well; they come from the same folder.

### 2. Load the sequence

1. Still in LOAD, select `NAME.SEQ` and press **LOAD**.
2. The MPC asks which sequence number to load into. Sequence **01** is the
   simplest choice if nothing else is loaded. Confirm with **DO IT**.

### 3. Check it in MAIN

1. Press **MAIN**.
2. The **Sq:** field at the top should show the sequence you just loaded
   (`NAME`). If it doesn't, move the cursor onto it and turn the DATA wheel.
3. Move the cursor to the **Trk:** field and turn the wheel through tracks
   1, 2, 3... Each one should show the loop's name, and its **Pgm:** field should
   show `NAME`. If a Pgm field shows a different program, select `NAME` there.
4. The sequence is already set to loop (LOOP: TO BAR 1), so it repeats until
   you stop it.

### 4. Play, then switch to TRACK MUTE

1. Press **PLAY START**. All loops play together.
2. Press the **TRACK MUTE** button. It is its own button, in the row with
   FULL LEVEL, 16 LEVELS and NEXT SEQ, not a MODE pad. The screen shows 16
   track names laid out like the pads.
3. Hit a pad to **mute** that track (that loop); hit it again to **unmute** it.
   Pad 1 is loop 1, pad 2 is loop 2, and so on. The screen shows which tracks
   are muted.
4. **PLAY** keeps playing while you switch modes, so you can stay in TRACK MUTE
   the whole time you perform. **STOP** stops; **PLAY START** starts again from
   bar 1.

### Song sections

A section is simply a set of unmuted pads. For example:

| Section | Pads on            |
|---------|--------------------|
| Intro   | 1 (drums)          |
| Verse   | 1, 2 (drums, bass) |
| Chorus  | 1, 2, 3, 4         |
| Break   | 3 only             |

To start a song with only the intro, go to TRACK MUTE **before** pressing PLAY
START and mute everything except pad 1. Mutes stay set when you stop and start.

### Things to know

- **When a mute is heard.** Each loop is triggered once at the start of each of
  its own passes. Muting a track stops new triggers; whether the MPC also cuts
  the loop that is already sounding is not something I've been able to test.
  If it doesn't, a mute is heard at that loop's next pass, and an unmute starts
  at its next pass. Either way, **1- and 2-bar loops switch faster than 8-bar
  loops**. If you need changes on the bar, hit the pad just before the bar
  line.
- **Memory.** A stock MPC1000 has 16 MB of sample memory (128 MB with the
  upgrade). The tab shows the total; tick **Make mono** to halve it.
- **The loops are one-shots** set to mono voice overlap, so a retrigger never
  doubles up. Don't change the pads to NOTE ON in the program, or loops will
  stop when the note ends.
- **Loop 17 and up** would need bank B, which TRACK MUTE shows on its second
  page (tracks 17-32). onethou keeps to 16 so everything fits on one page.
- The sequence file format isn't published by Akai; onethou writes it based on
  sequences saved by real MPC1000s. If a sequence won't load or plays wrong,
  save an empty 1-bar sequence on your MPC and compare, or send it in.
