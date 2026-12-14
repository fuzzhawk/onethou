#include "MultiLoop.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"
#include "../mpc/Sequence.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace onethou::project {

namespace {
double storedBpm(double bpm) { return std::clamp(std::round(bpm * 10.0) / 10.0, 30.0, 300.0); }
}

std::string LiveOneShot::label() const {
    for (const auto& s : sources)
        if (!s.empty()) return s.mpcName.empty() ? acm::pathStem(s.path) : s.mpcName;
    return "(empty)";
}

bool isLoopPad(const LiveLoopSettings& s, int pad) {
    return pad >= 0 && pad < std::min<int>(static_cast<int>(s.loops.size()), kMaxLiveLoops);
}

int freeLivePad(const LiveLoopSettings& s, int preferred, int ignore) {
    const auto free = [&](int pad) {
        if (pad < 0 || pad >= mpc::kPads || isLoopPad(s, pad)) return false;
        for (std::size_t i = 0; i < s.oneShots.size(); ++i)
            if (static_cast<int>(i) != ignore && s.oneShots[i].pad == pad) return false;
        return true;
    };
    if (free(preferred)) return preferred;
    for (int p = 16; p < mpc::kPads; ++p)
        if (free(p)) return p;
    for (int p = 0; p < 16; ++p)
        if (free(p)) return p;
    return -1;
}

int liveSequenceBars(const LiveLoopSettings& s) {
    long long bars = 1;
    for (const auto& l : s.loops) {
        const long long b = std::max(1, l.bars);
        bars = std::lcm(bars, b);
        if (bars > mpc::kMaxSequenceBars) break;
    }
    if (bars > mpc::kMaxSequenceBars) {
        // No common length fits: fall back to the longest loop; shorter ones
        // then restart on their own grid and the odd one is cut at the end.
        bars = 1;
        for (const auto& l : s.loops) bars = std::max<long long>(bars, l.bars);
    }
    return static_cast<int>(bars);
}

double liveStretch(const LiveLoop& loop, const LiveLoopSettings& s) {
    if (loop.sourceSeconds <= 0.0 || loop.bars <= 0) return 0.0;
    const double target = 60.0 * loop.bars * std::clamp(s.beatsPerBar, 1, 16) / storedBpm(s.bpm);
    return loop.sourceSeconds / target;
}

audio::SamplePtr renderLiveLoop(const LiveLoop& loop, const LiveLoopSettings& s, std::string* error) {
    std::string err;
    auto source = audio::loadAudio(loop.path, &err);
    if (!source) {
        if (error) *error = err;
        return nullptr;
    }
    dsp::RenderSettings r;
    r.normalise = s.normalise;
    r.forceMono = s.forceMono;
    r.fadeOutMs = 0.0f;          // a fade at the end of a loop is a dip every pass
    r.gainDb = loop.levelDb;
    auto rendered = dsp::renderForMpc(*source, r);
    const double seconds = 60.0 * std::max(1, loop.bars) * std::clamp(s.beatsPerBar, 1, 16) / storedBpm(s.bpm);
    const auto frames = static_cast<std::int64_t>(std::llround(seconds * dsp::kMpcSampleRate));
    auto fitted = rendered ? dsp::fitToLength(*rendered, frames) : nullptr;
    if (!fitted && error) *error = "could not render";
    return fitted;
}

ExportReport exportLiveLoops(const LiveLoopSettings& s, const std::string& folder, const ProgressFn& progress) {
    ExportReport report;
    report.folder = folder;
    if (s.loops.empty()) {
        report.error = "add at least one loop";
        return report;
    }
    if (!acm::createDirectories(folder)) {
        report.error = "could not create " + folder;
        return report;
    }

    const std::string base = mpc::smartName(s.name.empty() ? "LIVE" : s.name);
    const double bpm = storedBpm(s.bpm);
    const int beats = std::clamp(s.beatsPerBar, 1, 16);

    mpc::Program program;
    mpc::Sequence seq;
    seq.bpm = bpm;
    seq.beatsPerBar = beats;
    seq.bars = liveSequenceBars(s);
    seq.loop = true;

    std::vector<std::string> taken;
    const int count = std::min<int>(static_cast<int>(s.loops.size()), kMaxLiveLoops);

    for (int i = 0; i < count; ++i) {
        const LiveLoop& loop = s.loops[static_cast<std::size_t>(i)];
        if (progress) progress(static_cast<float>(i) / count, "loop " + std::to_string(i + 1) + ": " + acm::pathLeaf(loop.path));

        std::string err;
        auto fitted = renderLiveLoop(loop, s, &err);
        if (!fitted) {
            report.warnings.push_back(acm::pathLeaf(loop.path) + ": " + err);
            continue;
        }
        const int bars = std::max(1, loop.bars);
        const double stretch = liveStretch(loop, s);
        if (stretch > 0.0 && std::abs(stretch - 1.0) > 0.03)
            report.warnings.push_back(acm::pathLeaf(loop.path) + ": speed changed by "
                                      + std::to_string(static_cast<int>(std::lround((stretch - 1.0) * 100.0)))
                                      + "% to fit (pitch moves with it)");

        const std::string name = mpc::uniqueName(loop.name.empty() ? acm::pathStem(loop.path) : loop.name, taken);
        if (!dsp::writeWav16(acm::pathJoin(folder, name + ".WAV"), *fitted, &err)) {
            report.warnings.push_back(name + ".WAV: " + err);
            continue;
        }
        ++report.samplesWritten;

        // Pad i: one shot, mono, full level whatever the velocity.
        auto& pad = program.pads[static_cast<std::size_t>(i)];
        pad.layers[0].name = name;
        pad.layers[0].playMode = mpc::PlayMode::OneShot;
        pad.voiceOverlap = mpc::VoiceOverlap::Mono;
        pad.decay = 0;
        pad.velocityToLevel = 0;

        // Track i+1 plays only this pad, once per pass of the loop.
        const int track = i + 1;
        seq.trackProgram[track] = base;
        seq.trackName[track] = name;
        const auto loopTicks = static_cast<std::uint32_t>(bars * beats * mpc::kTicksPerQuarter);
        for (std::uint32_t tick = 0; tick < seq.lengthTicks(); tick += loopTicks) {
            mpc::NoteEvent e;
            e.tick = tick;
            e.track = track;
            e.note = program.padNote[static_cast<std::size_t>(i)];
            e.velocity = 127;
            e.length = static_cast<int>(std::min<std::uint32_t>(loopTicks, 0xFFFF));
            seq.events.push_back(e);
        }
    }

    // Finger-drumming pads: copied whole, samples written alongside the loops.
    {
        SampleWriter writer;
        writer.folder = folder;
        writer.report = &report;
        writer.takenNames = taken;
        std::vector<int> used;
        int n = 0;
        for (const auto& shot : s.oneShots) {
            ++n;
            if (progress)
                progress(0.95f, "one-shot " + std::to_string(n) + ": " + shot.label());
            if (shot.pad < 0 || shot.pad >= mpc::kPads || isLoopPad(s, shot.pad)
                || std::find(used.begin(), used.end(), shot.pad) != used.end()) {
                report.warnings.push_back(shot.label() + ": pad " + mpc::padLabel(std::clamp(shot.pad, 0, 63))
                                          + " is taken by a loop or another one-shot; skipped");
                continue;
            }
            used.push_back(shot.pad);
            auto& pad = program.pads[static_cast<std::size_t>(shot.pad)];
            pad = shot.settings;
            for (int l = 0; l < mpc::kLayers; ++l) {
                const auto& src = shot.sources[static_cast<std::size_t>(l)];
                auto& layer = pad.layers[static_cast<std::size_t>(l)];
                layer.name = src.empty() ? std::string{} : writer.write(src.path, src.render, src.mpcName);
            }
        }
        taken = writer.takenNames;
    }

    if (report.samplesWritten == 0) {
        report.error = "none of the loops could be written";
        return report;
    }

    std::string err;
    const auto pgm = mpc::writeProgram(program);
    if (!acm::writeFileBytes(acm::pathJoin(folder, base + ".PGM"), pgm.data(), pgm.size(), &err)) {
        report.error = err;
        return report;
    }
    const auto seqBytes = mpc::writeSequence(seq);
    if (!acm::writeFileBytes(acm::pathJoin(folder, base + ".SEQ"), seqBytes.data(), seqBytes.size(), &err)) {
        report.error = err;
        return report;
    }
    report.programsWritten = 1;
    report.ok = true;
    if (progress) progress(1.0f, "done");
    return report;
}

} // namespace onethou::project
