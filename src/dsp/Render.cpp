#include "Render.h"

#include "../core/FileIo.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace onethou::dsp {

namespace {

constexpr double kPi = 3.14159265358979323846;

float dbToGain(float db) { return std::pow(10.0f, db / 20.0f); }

// Precomputed windowed-sinc kernel, sampled at kPhases sub-sample offsets.
struct SincKernel {
    static constexpr int kHalfTaps = 64;
    static constexpr int kTaps = kHalfTaps * 2;
    static constexpr int kPhases = 1024;

    double cutoff = 1.0;   // relative to the input Nyquist
    std::vector<float> table;   // (kPhases + 1) * kTaps

    explicit SincKernel(double c) : cutoff(c) {
        table.resize(static_cast<std::size_t>(kPhases + 1) * kTaps);
        for (int p = 0; p <= kPhases; ++p) {
            const double frac = static_cast<double>(p) / kPhases;
            for (int t = 0; t < kTaps; ++t) {
                // Tap t sits at offset (t - kHalfTaps + 1 - frac) from the read point.
                const double x = static_cast<double>(t - kHalfTaps + 1) - frac;
                const double sincArg = x * cutoff;
                const double sinc = std::abs(sincArg) < 1e-9 ? 1.0 : std::sin(kPi * sincArg) / (kPi * sincArg);
                // Blackman-Harris over the kernel's span.
                const double n = (x + kHalfTaps) / (2.0 * kHalfTaps);
                double w = 0.0;
                if (n >= 0.0 && n <= 1.0)
                    w = 0.35875 - 0.48829 * std::cos(2 * kPi * n) + 0.14128 * std::cos(4 * kPi * n)
                      - 0.01168 * std::cos(6 * kPi * n);
                table[static_cast<std::size_t>(p) * kTaps + static_cast<std::size_t>(t)] =
                    static_cast<float>(sinc * w * cutoff);
            }
        }
    }

    float read(const float* data, std::int64_t length, double position) const {
        const auto base = static_cast<std::int64_t>(std::floor(position));
        const double frac = position - static_cast<double>(base);
        const double phase = frac * kPhases;
        const int p0 = std::min(static_cast<int>(phase), kPhases - 1);
        const float mix = static_cast<float>(phase - p0);
        const float* k0 = &table[static_cast<std::size_t>(p0) * kTaps];
        const float* k1 = k0 + kTaps;

        float sum = 0.0f;
        const std::int64_t first = base - kHalfTaps + 1;
        for (int t = 0; t < kTaps; ++t) {
            const std::int64_t i = first + t;
            if (i < 0 || i >= length) continue;
            const float k = k0[t] + (k1[t] - k0[t]) * mix;
            sum += data[i] * k;
        }
        return sum;
    }
};

std::uint32_t rng = 0x12345678u;
float noise() {   // uniform -0.5..0.5, xorshift
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float>(rng) / 4294967296.0f - 0.5f;
}

void put16(std::vector<std::uint8_t>& b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v & 0xFF));
    b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
}
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}

} // namespace

float peakOf(const SampleBuffer& buffer) {
    float peak = 0.0f;
    for (int c = 0; c < buffer.channels(); ++c) {
        const float* d = buffer.channel(c);
        for (std::int64_t i = 0; i < buffer.frames(); ++i) peak = std::max(peak, std::abs(d[i]));
    }
    return peak;
}

std::shared_ptr<SampleBuffer> slice(const SampleBuffer& source, std::int64_t start, std::int64_t end) {
    start = std::clamp<std::int64_t>(start, 0, source.frames());
    end = std::clamp<std::int64_t>(end, start, source.frames());
    auto out = std::make_shared<SampleBuffer>(source.channels(), std::max<std::int64_t>(1, end - start),
                                              source.sampleRate());
    for (int c = 0; c < source.channels(); ++c) {
        float* dst = out->channelForWrite(c);
        if (end > start)
            std::memcpy(dst, source.channel(c) + start, sizeof(float) * static_cast<std::size_t>(end - start));
        else
            dst[0] = 0.0f;
    }
    out->sourcePath = source.sourcePath;
    out->displayName = source.displayName;
    return out;
}

std::shared_ptr<SampleBuffer> resampleSinc(const SampleBuffer& source, double targetRate) {
    if (source.empty() || targetRate <= 0.0) return nullptr;
    if (std::abs(source.sampleRate() - targetRate) < 1e-6) {
        auto copy = slice(source, 0, source.frames());
        return copy;
    }

    const double ratio = source.sampleRate() / targetRate;   // input frames per output frame
    const auto outFrames = std::max<std::int64_t>(
        1, static_cast<std::int64_t>(std::llround(static_cast<double>(source.frames()) / ratio)));
    // Below 1 when downsampling: the kernel's band edge moves down with it.
    const SincKernel kernel(std::min(1.0, 1.0 / ratio) * 0.91);

    auto out = std::make_shared<SampleBuffer>(source.channels(), outFrames, targetRate);
    for (int c = 0; c < source.channels(); ++c) {
        const float* src = source.channel(c);
        float* dst = out->channelForWrite(c);
        for (std::int64_t i = 0; i < outFrames; ++i)
            dst[i] = kernel.read(src, source.frames(), static_cast<double>(i) * ratio);
    }
    out->sourcePath = source.sourcePath;
    out->displayName = source.displayName;
    out->detectedBpm = source.detectedBpm;
    return out;
}

std::shared_ptr<SampleBuffer> fitToLength(const SampleBuffer& source, std::int64_t frames) {
    if (source.empty() || frames <= 0) return nullptr;
    if (frames == source.frames()) return slice(source, 0, frames);
    // Resample as if the source ran at a different rate, then relabel.
    const double fakeTarget = source.sampleRate() * static_cast<double>(frames)
                            / static_cast<double>(source.frames());
    auto stretched = resampleSinc(source, fakeTarget);
    if (!stretched) return nullptr;
    auto out = std::make_shared<SampleBuffer>(stretched->channels(), frames, source.sampleRate());
    for (int c = 0; c < out->channels(); ++c) {
        float* dst = out->channelForWrite(c);
        const float* src = stretched->channel(c);
        for (std::int64_t i = 0; i < frames; ++i) dst[i] = i < stretched->frames() ? src[i] : 0.0f;
    }
    out->sourcePath = source.sourcePath;
    out->displayName = source.displayName;
    return out;
}

std::shared_ptr<SampleBuffer> renderForMpc(const SampleBuffer& source, const RenderSettings& s) {
    if (source.empty()) return nullptr;

    std::int64_t start = std::clamp<std::int64_t>(s.trimStart, 0, source.frames() - 1);
    std::int64_t end = s.trimEnd > 0 ? std::clamp<std::int64_t>(s.trimEnd, start + 1, source.frames())
                                     : source.frames();

    // Leading silence.
    if (s.trimSilenceDb > -120.0f) {
        const float threshold = dbToGain(s.trimSilenceDb);
        std::int64_t first = start;
        bool found = false;
        for (; first < end && !found; ++first)
            for (int c = 0; c < source.channels(); ++c)
                if (std::abs(source.channel(c)[first]) >= threshold) { found = true; break; }
        if (found) start = std::max(start, first - 1);
    }

    const int outChannels = (s.forceMono || source.channels() == 1) ? 1 : 2;
    const std::int64_t frames = end - start;
    auto work = std::make_shared<SampleBuffer>(outChannels, frames, source.sampleRate());

    for (int c = 0; c < outChannels; ++c) {
        float* dst = work->channelForWrite(c);
        if (outChannels == 1) {
            // Fold everything down: plain average, the MPC has no pan law to honour.
            const float scale = 1.0f / static_cast<float>(source.channels());
            for (std::int64_t i = 0; i < frames; ++i) {
                float sum = 0.0f;
                for (int k = 0; k < source.channels(); ++k) sum += source.channel(k)[start + i];
                dst[i] = sum * scale;
            }
        } else {
            const float* src = source.channelWrapped(c);
            std::memcpy(dst, src + start, sizeof(float) * static_cast<std::size_t>(frames));
        }
        if (s.reverse) std::reverse(dst, dst + frames);
    }

    auto out = resampleSinc(*work, kMpcSampleRate);
    if (!out) return nullptr;

    // Fades in output frames, after resampling, so their length is exact.
    const auto fadeIn = static_cast<std::int64_t>(s.fadeInMs * 0.001 * kMpcSampleRate);
    const auto fadeOut = static_cast<std::int64_t>(s.fadeOutMs * 0.001 * kMpcSampleRate);
    for (int c = 0; c < out->channels(); ++c) {
        float* d = out->channelForWrite(c);
        const std::int64_t n = out->frames();
        for (std::int64_t i = 0; i < std::min(fadeIn, n); ++i)
            d[i] *= static_cast<float>(i) / static_cast<float>(fadeIn);
        for (std::int64_t i = 0; i < std::min(fadeOut, n); ++i)
            d[n - 1 - i] *= static_cast<float>(i) / static_cast<float>(fadeOut);
    }

    float gain = dbToGain(s.gainDb);
    if (s.normalise) {
        const float peak = peakOf(*out);
        if (peak > 1e-6f) gain *= dbToGain(s.normaliseDb) / peak;
    }
    if (std::abs(gain - 1.0f) > 1e-6f)
        for (int c = 0; c < out->channels(); ++c) {
            float* d = out->channelForWrite(c);
            for (std::int64_t i = 0; i < out->frames(); ++i) d[i] *= gain;
        }

    out->sourcePath = source.sourcePath;
    out->displayName = source.displayName;
    out->detectedBpm = source.detectedBpm;
    out->buildOverview(1024);
    return out;
}

std::vector<std::uint8_t> encodeWav16(const SampleBuffer& buffer) {
    const int channels = std::max(1, buffer.channels());
    const auto frames = static_cast<std::uint32_t>(buffer.frames());
    const auto rate = static_cast<std::uint32_t>(std::lround(buffer.sampleRate()));
    const std::uint32_t dataBytes = frames * static_cast<std::uint32_t>(channels) * 2u;

    std::vector<std::uint8_t> b;
    b.reserve(44 + dataBytes);
    b.insert(b.end(), { 'R', 'I', 'F', 'F' });
    put32(b, 36 + dataBytes);
    b.insert(b.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    put32(b, 16);
    put16(b, 1);                                     // PCM
    put16(b, static_cast<std::uint32_t>(channels));
    put32(b, rate);
    put32(b, rate * static_cast<std::uint32_t>(channels) * 2u);
    put16(b, static_cast<std::uint32_t>(channels * 2));
    put16(b, 16);
    b.insert(b.end(), { 'd', 'a', 't', 'a' });
    put32(b, dataBytes);

    for (std::uint32_t i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) {
            const float v = buffer.channel(c)[i] * 32767.0f + noise() + noise();
            const auto q = static_cast<std::int32_t>(std::lround(std::clamp(v, -32768.0f, 32767.0f)));
            put16(b, static_cast<std::uint32_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(q))));
        }
    return b;
}

bool writeWav16(const std::string& utf8Path, const SampleBuffer& buffer, std::string* error) {
    const auto bytes = encodeWav16(buffer);
    return acm::writeFileBytes(utf8Path, bytes.data(), bytes.size(), error);
}

} // namespace onethou::dsp
