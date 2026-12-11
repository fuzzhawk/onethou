// The MPC1000 sequence (.SEQ), "MPC1000 SEQ 4.40", as the MPC itself writes it.
//
// No public spec exists for this file. The layout below comes from sequences
// saved by an MPC1000 (see docs/SEQ_FORMAT.md for the evidence and what is
// still unknown):
//
//   0x0000  u32 file size
//   0x0004  "MPC1000 SEQ 4.40"
//   0x0014  flags as the MPC writes them for a looping sequence
//   0x001C  u16 bars
//   0x0020  u16 tempo x 10
//   0x0030  bar table: (bars + 1) x u32, each = start tick | 0x60 << 24
//   0x0FD0  65 track entries x 0x30 (entry 0 unused; entries 1..64 = tracks 1..64)
//             +0x00 name (16)  +0x11 program name (16)  +0x22.. settings
//   0x1C00  16-byte marker
//   0x1C10  events, 16 bytes each, in time order:
//             u32 tick, u8 track, u8 0x90, u8 note, u8 velocity, u16 length, 6 x 0
//           ended by a 16-byte record whose tick is 0x7FFFFFFF.
//
// Resolution is 96 ticks per quarter note.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace onethou::mpc {

inline constexpr int kTicksPerQuarter = 96;
inline constexpr int kMaxSequenceBars = 999;

struct NoteEvent {
    std::uint32_t tick = 0;
    int track = 1;          // 1..64
    int note = 37;          // MIDI note the drum program maps to a pad
    int velocity = 127;     // 1..127
    int length = 96;        // ticks
};

struct Sequence {
    double bpm = 120.0;     // 30.0..300.0, stored to 0.1
    int bars = 1;           // 1..999
    int beatsPerBar = 4;    // 4/4 unless set otherwise
    bool loop = true;       // loop back to bar 1 at the end

    // The program each drum track plays. Track 1 is the one a fresh MPC
    // selects, so that is where the loop goes.
    std::string trackProgram[65];
    std::string trackName[65];

    std::vector<NoteEvent> events;

    int ticksPerBar() const { return kTicksPerQuarter * beatsPerBar; }
    std::uint32_t lengthTicks() const { return static_cast<std::uint32_t>(bars * ticksPerBar()); }
};

std::vector<std::uint8_t> writeSequence(const Sequence& sequence);

// Reads back the fields writeSequence writes. Used by the tests, and by the
// loop exporter to show what a template holds.
bool readSequence(const std::uint8_t* data, std::size_t size, Sequence& out,
                  std::string* error = nullptr);

} // namespace onethou::mpc
