// Live loops: several loops in one program and one sequence, each on its own
// pad AND its own sequencer track, so the MPC's TRACK MUTE mode turns the pads
// into mute switches while the sequence plays.
//
//   loop 1 -> pad A01, track 1     loop 2 -> pad A02, track 2   ...
//
// Every loop is stretched (by resampling) to a whole number of bars at the
// song tempo, and retriggered at the start of each of its own passes. The
// sequence is long enough for every loop to come round evenly (the least
// common multiple of their lengths, capped at 999 bars).
#pragma once

#include "Kit.h"
#include "../audio/Loader.h"

#include <array>
#include <string>
#include <vector>

namespace onethou::project {

struct LiveLoop {
    std::string path;
    std::string name;            // name on the MPC (16 chars); empty = from the file
    int bars = 4;                // how many bars this loop lasts at the song tempo
    double detectedBpm = 0.0;    // what the loop was recorded at (0 = unknown)
    double sourceSeconds = 0.0;  // the file's length (0 = unknown)
    float levelDb = 0.0f;        // trim between loops
};

// A pad for finger drumming, sent over from the kit tab: everything about
// the pad (layers, tuning, filters, mute group ...) and where its audio comes
// from. It plays only when hit; no track triggers it.
struct LiveOneShot {
    int pad = 16;                                          // 0..63, not a loop's pad
    mpc::Pad settings;
    std::array<LayerSource, mpc::kLayers> sources;

    std::string label() const;                             // for lists: first layer's name
};

struct LiveLoopSettings {
    std::vector<LiveLoop> loops;           // at most 16 (one MPC bank = one TRACK MUTE page)
    std::vector<LiveOneShot> oneShots;     // on any pad the loops leave free
    std::string name = "LIVE";             // program and sequence name
    double bpm = 120.0;
    int beatsPerBar = 4;
    bool normalise = true;
    bool forceMono = false;
};

inline constexpr int kMaxLiveLoops = 16;

// Loop i lives on pad i, so pads below the loop count are taken.
bool isLoopPad(const LiveLoopSettings& settings, int pad);
// The pad a new one-shot gets: `preferred` if it is free, else the first free
// pad from bank B on, else any free pad. -1 when all 64 are used.
int freeLivePad(const LiveLoopSettings& settings, int preferred, int ignoreOneShot = -1);

// The sequence length: every loop's bar count divides it.
int liveSequenceBars(const LiveLoopSettings& settings);

// How much a loop's speed (and pitch) changes to fit its bars at the song
// tempo, as a ratio (1 = none, 1.05 = 5% faster). 0 when unknown.
double liveStretch(const LiveLoop& loop, const LiveLoopSettings& settings);

// One loop exactly as it is written: rendered and fitted to its bars at the
// song tempo. Null (and `error` set) if it cannot be read.
audio::SamplePtr renderLiveLoop(const LiveLoop& loop, const LiveLoopSettings& settings, std::string* error = nullptr);

ExportReport exportLiveLoops(const LiveLoopSettings& settings, const std::string& folder,
                             const ProgressFn& progress = {});

} // namespace onethou::project
