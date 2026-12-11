// Song-mode export: a loop in, a ready-to-play MPC folder out.
//
// The folder holds NAME.PGM, the WAVs, and NAME.SEQ: a sequence at the loop's
// tempo, as many bars long as the loop, set to loop, with track 1 playing the
// program. Load the folder's program and sequence on the MPC, press PLAY, and
// the loop plays in time.
//
// Two layouts:
//  - Whole loop: the loop on pad A01, triggered once per pass at bar 1.
//  - Chopped: the loop cut at its transients (or into equal parts) across
//    pads A01 onwards, with one note per slice at the slice's own position, so
//    the sequence plays the loop back as written and the slices are free to be
//    rearranged on the MPC.
#pragma once

#include "Kit.h"
#include "../dsp/Tempo.h"

#include <string>

namespace onethou::project {

enum class LoopLayout { WholeLoop = 0, Chopped = 1 };
enum class SliceMethod { Transients = 0, Equal = 1 };

struct LoopExportSettings {
    std::string sourcePath;
    std::string name = "LOOP";          // used for the PGM, SEQ and sample names

    double bpm = 120.0;                 // as it will be stored (0.1 resolution)
    int bars = 4;
    int beatsPerBar = 4;

    // Resample the loop (a tiny pitch change) so it lasts exactly `bars` at
    // `bpm`. Without it, a loop at 93.37 bpm drifts against a sequence that
    // can only say 93.4.
    bool fitToTempo = true;

    LoopLayout layout = LoopLayout::WholeLoop;
    SliceMethod sliceMethod = SliceMethod::Transients;
    int sliceCount = 16;                // max slices for transients, exact for equal
    float sensitivity = 0.5f;

    dsp::RenderSettings render;         // trim, normalise, mono...

    // Pad settings for the loop/slices. Mono voice overlap means a pass that
    // overruns by a sample is cut cleanly by the next.
    bool monoVoices = true;
    int muteGroup = 0;                  // chopped slices: 0 = none
};

// Slice start positions, in frames of the *rendered, fitted* 44.1 kHz loop,
// for previewing the chop before export.
struct LoopPreview {
    std::shared_ptr<acm::SampleBuffer> audio;   // rendered + fitted, 44.1 kHz
    std::vector<std::int64_t> slices;           // frame positions, first = 0
    std::string error;
};

LoopPreview prepareLoop(const LoopExportSettings& settings);

ExportReport exportLoop(const LoopExportSettings& settings, const std::string& folder,
                        const ProgressFn& progress = {});

} // namespace onethou::project
