// Turning any decoded audio into a file the MPC1000 will load.
//
// The MPC1000 plays 16-bit, 44.1 kHz WAV, mono or stereo. Everything that
// reaches the card goes through renderForMpc(): trim, fades, gain, normalise,
// optional mono fold-down, band-limited resampling to 44.1 kHz, then 16-bit
// with TPDF dither.
#pragma once

#include "../audio/SampleBuffer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace onethou::dsp {

inline constexpr double kMpcSampleRate = 44100.0;

struct RenderSettings {
    // In source frames. end <= 0 means "to the end of the file".
    std::int64_t trimStart = 0;
    std::int64_t trimEnd = 0;

    float fadeInMs = 0.0f;
    // A few milliseconds of fade-out stops a click at a trim point that lands
    // mid-waveform. 0 turns it off.
    float fadeOutMs = 3.0f;

    bool normalise = true;
    float normaliseDb = -0.3f;  // peak target when normalising
    float gainDb = 0.0f;        // applied after normalising

    bool reverse = false;
    bool forceMono = false;     // stereo is kept stereo unless this is set

    // Drops anything below this level from the start of the (trimmed) sample,
    // in dBFS. Off when <= -120.
    float trimSilenceDb = -120.0f;
};

using acm::SampleBuffer;
using SamplePtr = std::shared_ptr<const SampleBuffer>;

// Applies the edits and converts to 44.1 kHz. The result is still float, so
// it can be previewed exactly as it will sound on the MPC.
std::shared_ptr<SampleBuffer> renderForMpc(const SampleBuffer& source, const RenderSettings& settings);

// Windowed-sinc resampling (128 taps, Blackman-Harris), low-passed at 91% of
// the lower of the two Nyquist frequencies so downsampling does not alias.
std::shared_ptr<SampleBuffer> resampleSinc(const SampleBuffer& source, double targetRate);

// Stretches or squeezes `source` (by resampling, so pitch follows) to exactly
// `frames` frames at the same nominal rate. Used to make a loop land exactly
// on the MPC's tempo grid.
std::shared_ptr<SampleBuffer> fitToLength(const SampleBuffer& source, std::int64_t frames);

// 16-bit PCM WAV with TPDF dither.
std::vector<std::uint8_t> encodeWav16(const SampleBuffer& buffer);
bool writeWav16(const std::string& utf8Path, const SampleBuffer& buffer, std::string* error = nullptr);

// A sub-range copy, frames [start, end).
std::shared_ptr<SampleBuffer> slice(const SampleBuffer& source, std::int64_t start, std::int64_t end);

// Peak over all channels.
float peakOf(const SampleBuffer& buffer);

} // namespace onethou::dsp
