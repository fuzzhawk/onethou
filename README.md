# onethou

A Windows 10 program for building programs and song projects for the
**Akai MPC1000**, for both the stock OS and JJOS.

Built on the same no-dependency C++ stack as acomposter: Direct3D 11, Win32 and
WASAPI. MP3, M4A/AAC, FLAC and WMA are decoded by Windows Media Foundation,
which is built into Windows 10.

## Download

Every push builds `onethou-windows-x64.zip` in GitHub Actions: open the
**Actions** tab, then the latest run, then **Artifacts**. Tagging `v*` (or
running the workflow with `release_tag`) publishes a release.

## What it does

**Browser** (left panel)
- One click previews a file. Arrow keys step through a folder and audition each file; Space stops.
- Search finds files in the current folder and every folder below it, matching all the words you type.
- Reads WAV, AIFF, MP3, M4A/AAC, FLAC and WMA (OGG/Opus if the Windows codec is installed).
- Drag files or folders onto pads, the loop view or randomizer rows. Dropping files from Explorer works too.

**Kit builder**
- 64 pads in banks A-D, 4 velocity layers per pad.
- Per layer: a trim with draggable start and end handles, normalise, gain, fades, reverse, make mono, trim leading silence, the name on the MPC, level, tune, velocity range, and one shot / note on.
- Every pad setting the PGM holds: voice overlap, mute group (32), attack, decay and decay mode, velocity to level, both filters (type, frequency, resonance, velocity to frequency, link), filter attenuation, mixer level and pan, output, FX send and level, MIDI note.
- Program settings: MIDI program change and both Q-Link sliders.
- **Pad MIDI notes from 0 to 127.** These include notes below the MPC's own 35-98 limit, for gear such as the Analog Rytm. There's also a "sequential notes from N" tool and a transpose-all control.
- Save and open kits (`.1kit`), or import an existing `.PGM`.
- Export writes `KIT.PGM` and 16-bit 44.1 kHz WAVs into one folder. Samples are resampled with a band-limited sinc filter and dithered. Stereo stays stereo unless you choose mono.

**Loop > Song**
- Detects tempo and bar count, from the file name, the loop length, or onsets.
- Whole-loop mode puts the loop on pad A01. Chopped mode slices it at transients or into equal parts, across A01 onwards.
- Fit to tempo resamples the loop slightly, so it lasts exactly N bars at the stored BPM and never drifts.
- Export writes `NAME.PGM`, `NAME.SEQ` and the WAVs. On the MPC, load the program and the sequence, then press PLAY.

**Live loops** (see [docs/LIVE_LOOPS.md](docs/LIVE_LOOPS.md) for the MPC steps)
- Up to 16 loops, each on its own pad (A01-A16) and its own sequencer track (1-16), in one program and one looping sequence.
- Each loop is fitted to a whole number of bars at the song tempo. Loops of different lengths are allowed: the sequence lasts long enough for all of them to come round evenly.
- Play mix and the pad grid preview it: click pads to mute and unmute loops, as TRACK MUTE does on the MPC.
- On the MPC, load the program and sequence, press PLAY START, then TRACK MUTE. Pads 1-16 switch the loops on and off, so you can build song sections live.

**Kit randomizer**
- Pick a folder for each pad, with or without subfolders, and export any number of programs.
- Files are drawn without repeats until a folder is used up. Each file is written once and shared by all the programs.
- Pad settings (mute groups, filters, notes) come from the kit open in the Kit tab.
- Preview the rolls, then open any of them in the Kit tab to tweak it.

## Building

```
cmake -B build -A x64 -DONETHOU_BUILD_TESTS=ON
cmake --build build --config Release
```

The file formats and DSP also build and test on Linux (`cmake -B build -DONETHOU_BUILD_TESTS=ON`).

See `docs/PGM_FORMAT.md` and `docs/SEQ_FORMAT.md`.
