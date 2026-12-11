// Tempo and transient detection for loops.
//
// A loop is not an arbitrary piece of music: it almost always lasts a whole
// number of bars. So the estimate combines two things - the tempo the onsets
// imply (autocorrelation of a spectral-flux envelope) and the tempos at which
// the file's length is a whole number of 4/4 bars - and picks the bar count
// whose tempo agrees best with what is heard. A tempo in the file name wins
// over both when there is one.
#pragma once

#include "../audio/SampleBuffer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace onethou::dsp {

struct TempoEstimate {
    double bpm = 0.0;          // 0 when nothing could be found
    int bars = 0;              // whole bars the loop spans at that tempo (0 = not a loop)
    int beatsPerBar = 4;
    double onsetBpm = 0.0;     // what the onsets alone suggest
    float confidence = 0.0f;   // 0..1
    std::string source;        // "file name", "loop length", "onsets"
};

struct TempoOptions {
    double minBpm = 70.0;
    double maxBpm = 180.0;
    int beatsPerBar = 4;
    // When true, the file is assumed to be a loop and the length is used.
    bool assumeLoop = true;
};

TempoEstimate estimateTempo(const acm::SampleBuffer& buffer, const std::string& fileName,
                            const TempoOptions& options = {});

// Onset strength, one value per hop. Exposed for the slicer and the UI.
std::vector<float> onsetEnvelope(const acm::SampleBuffer& buffer, int hop, int fftSize = 1024);

// Transient positions in frames, strongest `maxSlices` - 1 kept (the start of
// the file is always the first slice). `sensitivity` 0..1, higher = more slices.
std::vector<std::int64_t> detectTransients(const acm::SampleBuffer& buffer, int maxSlices,
                                           float sensitivity = 0.5f);

// Equal divisions: `count` slices across the buffer.
std::vector<std::int64_t> equalSlices(std::int64_t frames, int count);

// Moves each slice point back to the nearest preceding zero crossing (within
// ~2 ms) so cuts do not click.
void snapToZeroCrossings(const acm::SampleBuffer& buffer, std::vector<std::int64_t>& points);

} // namespace onethou::dsp
