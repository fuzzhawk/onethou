#include "Tempo.h"

#include "../audio/AudioFile.h"
#include "Fft.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace onethou::dsp {

namespace {

std::vector<float> monoMix(const acm::SampleBuffer& b) {
    std::vector<float> m(static_cast<std::size_t>(b.frames()), 0.0f);
    const float scale = 1.0f / static_cast<float>(std::max(1, b.channels()));
    for (int c = 0; c < b.channels(); ++c) {
        const float* d = b.channel(c);
        for (std::int64_t i = 0; i < b.frames(); ++i) m[static_cast<std::size_t>(i)] += d[i] * scale;
    }
    return m;
}

// Autocorrelation score of the onset envelope at a lag given in (fractional)
// hops, summed over the first few multiples so a tempo whose beats line up
// with the pattern for a whole bar scores above its half or double.
double periodScore(const std::vector<float>& env, double lag) {
    if (lag < 1.0) return 0.0;
    double score = 0.0;
    for (int multiple = 1; multiple <= 4; ++multiple) {
        const double l = lag * multiple;
        const auto li = static_cast<std::size_t>(l);
        if (li + 1 >= env.size()) break;
        const double frac = l - static_cast<double>(li);
        double sum = 0.0;
        for (std::size_t i = 0; i + li + 1 < env.size(); ++i) {
            const double shifted = env[i + li] * (1.0 - frac) + env[i + li + 1] * frac;
            sum += env[i] * shifted;
        }
        score += sum / static_cast<double>(env.size() - li) / multiple;
    }
    return score;
}

} // namespace

std::vector<float> onsetEnvelope(const acm::SampleBuffer& buffer, int hop, int fftSize) {
    std::vector<float> env;
    if (buffer.empty() || hop <= 0) return env;

    const auto mono = monoMix(buffer);
    acm::dsp::Fft fft(fftSize);
    std::vector<float> mag, previous(static_cast<std::size_t>(fft.size() / 2), 0.0f);
    std::vector<float> block(static_cast<std::size_t>(fft.size()), 0.0f);

    for (std::int64_t pos = 0; pos < buffer.frames(); pos += hop) {
        const std::int64_t start = pos - fft.size() / 2;
        for (int i = 0; i < fft.size(); ++i) {
            const std::int64_t s = start + i;
            block[static_cast<std::size_t>(i)] = (s >= 0 && s < buffer.frames()) ? mono[static_cast<std::size_t>(s)] : 0.0f;
        }
        fft.magnitude(block.data(), fft.size(), mag, true);
        // Log-compressed, half-wave rectified spectral flux.
        float flux = 0.0f;
        for (std::size_t k = 1; k < mag.size(); ++k) {
            const float v = std::log1p(100.0f * mag[k]);
            const float d = v - previous[k];
            if (d > 0.0f) flux += d;
            previous[k] = v;
        }
        env.push_back(flux);
    }

    // Remove the slow trend so sustained loud passages do not dominate.
    std::vector<float> out(env.size(), 0.0f);
    const int radius = 8;
    for (std::size_t i = 0; i < env.size(); ++i) {
        float sum = 0.0f;
        int n = 0;
        for (int k = -radius; k <= radius; ++k) {
            const auto j = static_cast<std::int64_t>(i) + k;
            if (j < 0 || j >= static_cast<std::int64_t>(env.size())) continue;
            sum += env[static_cast<std::size_t>(j)];
            ++n;
        }
        out[i] = std::max(0.0f, env[i] - sum / static_cast<float>(std::max(1, n)));
    }
    return out;
}

TempoEstimate estimateTempo(const acm::SampleBuffer& buffer, const std::string& fileName,
                            const TempoOptions& options) {
    TempoEstimate result;
    result.beatsPerBar = options.beatsPerBar;
    if (buffer.empty()) return result;

    const double duration = buffer.durationSeconds();
    const double nameBpm = buffer.detectedBpm > 0.0 ? buffer.detectedBpm
                                                    : acm::audiofile::guessBpmFromName(fileName);

    // -- onsets --------------------------------------------------------------
    const int hop = std::max(64, static_cast<int>(buffer.sampleRate() / 200.0));   // ~5 ms
    const double hopsPerSecond = buffer.sampleRate() / hop;
    const auto env = onsetEnvelope(buffer, hop);

    double bestOnsetBpm = 0.0, bestOnsetScore = 0.0, totalScore = 0.0;
    int scored = 0;
    for (double bpm = options.minBpm; bpm <= options.maxBpm; bpm += 0.5) {
        const double lag = hopsPerSecond * 60.0 / bpm;
        const double s = periodScore(env, lag);
        totalScore += s;
        ++scored;
        if (s > bestOnsetScore) {
            bestOnsetScore = s;
            bestOnsetBpm = bpm;
        }
    }
    result.onsetBpm = bestOnsetBpm;
    const double meanScore = scored ? totalScore / scored : 0.0;

    const auto scoreFor = [&](double bpm) {
        // Fold into the search range first, so a candidate at double or half the
        // heard tempo is judged on the beat it implies.
        while (bpm > options.maxBpm) bpm *= 0.5;
        while (bpm < options.minBpm && bpm > 0.0) bpm *= 2.0;
        return periodScore(env, hopsPerSecond * 60.0 / bpm);
    };

    // -- file name -------------------------------------------------------------
    if (nameBpm >= 40.0 && nameBpm <= 300.0) {
        result.bpm = nameBpm;
        result.source = "file name";
        result.confidence = 0.9f;
        const double beats = duration * nameBpm / 60.0;
        const double bars = beats / options.beatsPerBar;
        if (std::abs(bars - std::round(bars)) < 0.08 && std::round(bars) >= 1.0)
            result.bars = static_cast<int>(std::round(bars));
        else
            result.bars = std::max(1, static_cast<int>(std::ceil(bars - 0.05)));
        return result;
    }

    // -- loop length -----------------------------------------------------------
    if (options.assumeLoop && duration > 0.5) {
        double bestScore = -1.0;
        for (int bars : { 1, 2, 4, 8, 16, 32, 3, 6, 12 }) {
            const double bpm = 60.0 * bars * options.beatsPerBar / duration;
            if (bpm < options.minBpm * 0.999 || bpm > options.maxBpm * 1.001) continue;
            double s = scoreFor(bpm);
            // Power-of-two bar counts are far more common in loops.
            if (bars == 3 || bars == 6 || bars == 12) s *= 0.8;
            // Agreement with the onset tempo (or its double/half) is a strong hint.
            for (double f : { 1.0, 2.0, 0.5 })
                if (bestOnsetBpm > 0.0 && std::abs(bpm - bestOnsetBpm * f) < 2.0) s *= 1.25;
            if (s > bestScore) {
                bestScore = s;
                result.bpm = bpm;
                result.bars = bars;
            }
        }
        if (result.bpm > 0.0) {
            result.source = "loop length";
            result.confidence = static_cast<float>(
                std::clamp(meanScore > 0.0 ? (bestScore / meanScore - 1.0) * 0.5 : 0.5, 0.2, 1.0));
            return result;
        }
    }

    // -- onsets only -----------------------------------------------------------
    result.bpm = bestOnsetBpm;
    result.source = "onsets";
    const double bars = duration * bestOnsetBpm / 60.0 / options.beatsPerBar;
    result.bars = std::max(1, static_cast<int>(std::round(bars)));
    result.confidence = static_cast<float>(
        std::clamp(meanScore > 0.0 ? (bestOnsetScore / meanScore - 1.0) * 0.5 : 0.0, 0.0, 1.0));
    return result;
}

std::vector<std::int64_t> equalSlices(std::int64_t frames, int count) {
    std::vector<std::int64_t> points;
    count = std::max(1, count);
    for (int i = 0; i < count; ++i)
        points.push_back(frames * i / count);
    return points;
}

std::vector<std::int64_t> detectTransients(const acm::SampleBuffer& buffer, int maxSlices,
                                           float sensitivity) {
    std::vector<std::int64_t> points{ 0 };
    if (buffer.empty() || maxSlices <= 1) return points;

    const int hop = 256;
    const auto env = onsetEnvelope(buffer, hop, 1024);
    if (env.size() < 3) return points;

    // Peaks above an adaptive threshold, at least ~50 ms apart.
    const float maxValue = *std::max_element(env.begin(), env.end());
    const float threshold = maxValue * (0.6f - 0.55f * std::clamp(sensitivity, 0.0f, 1.0f));
    const int minGap = std::max(1, static_cast<int>(0.05 * buffer.sampleRate() / hop));

    struct Peak { std::size_t index; float value; };
    std::vector<Peak> peaks;
    for (std::size_t i = 1; i + 1 < env.size(); ++i)
        if (env[i] >= threshold && env[i] >= env[i - 1] && env[i] > env[i + 1])
            peaks.push_back({ i, env[i] });

    std::sort(peaks.begin(), peaks.end(), [](const Peak& a, const Peak& b) { return a.value > b.value; });
    std::vector<std::size_t> chosen;
    for (const auto& p : peaks) {
        if (static_cast<int>(chosen.size()) >= maxSlices - 1) break;
        if (static_cast<int>(p.index) < minGap) continue;   // the start is slice 0 already
        bool clear = true;
        for (auto c : chosen)
            if (std::abs(static_cast<int>(c) - static_cast<int>(p.index)) < minGap) { clear = false; break; }
        if (clear) chosen.push_back(p.index);
    }
    std::sort(chosen.begin(), chosen.end());
    for (auto c : chosen) {
        // The flux peak trails the attack by about half an analysis window.
        const std::int64_t frame = static_cast<std::int64_t>(c) * hop - hop;
        points.push_back(std::clamp<std::int64_t>(frame, 1, buffer.frames() - 1));
    }
    snapToZeroCrossings(buffer, points);
    return points;
}

void snapToZeroCrossings(const acm::SampleBuffer& buffer, std::vector<std::int64_t>& points) {
    if (buffer.empty()) return;
    const auto window = static_cast<std::int64_t>(buffer.sampleRate() * 0.002);
    const float* d = buffer.channel(0);
    for (auto& p : points) {
        if (p <= 0) continue;
        for (std::int64_t i = p; i > std::max<std::int64_t>(1, p - window); --i) {
            if ((d[i - 1] <= 0.0f && d[i] >= 0.0f) || (d[i - 1] >= 0.0f && d[i] <= 0.0f)) {
                p = i;
                break;
            }
        }
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
}

} // namespace onethou::dsp
