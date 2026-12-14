#include "LoopExport.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"
#include "../mpc/Sequence.h"

#include <algorithm>
#include <cmath>

namespace onethou::project {

namespace {

double storedBpm(double bpm) { return std::clamp(std::round(bpm * 10.0) / 10.0, 30.0, 300.0); }

} // namespace

LoopPreview prepareLoop(const LoopExportSettings& s) {
    LoopPreview preview;
    auto source = audio::loadAudio(s.sourcePath, &preview.error);
    if (!source) return preview;

    // Loops keep their own level shape; no fade-out unless asked, because a
    // fade at the end of a loop is a dip at every bar line.
    auto rendered = dsp::renderForMpc(*source, s.render);
    if (!rendered) {
        preview.error = "could not render the loop";
        return preview;
    }

    if (s.fitToTempo && s.bars > 0) {
        const double seconds = 60.0 * s.bars * s.beatsPerBar / storedBpm(s.bpm);
        const auto frames = static_cast<std::int64_t>(std::llround(seconds * dsp::kMpcSampleRate));
        auto fitted = dsp::fitToLength(*rendered, frames);
        if (fitted) {
            fitted->buildOverview(1024);
            rendered = fitted;
        }
    }
    preview.audio = rendered;

    if (s.layout == LoopLayout::Chopped) {
        const int count = std::clamp(s.sliceCount, 2, mpc::kPads);
        if (s.sliceMethod == SliceMethod::Equal) {
            preview.slices = dsp::equalSlices(rendered->frames(), count);
            dsp::snapToZeroCrossings(*rendered, preview.slices);
        } else {
            preview.slices = dsp::detectTransients(*rendered, count, s.sensitivity);
        }
        if (preview.slices.empty() || preview.slices.front() != 0)
            preview.slices.insert(preview.slices.begin(), 0);
    } else {
        preview.slices = { 0 };
    }
    return preview;
}

ExportReport exportLoop(const LoopExportSettings& s, const std::string& folder, const ProgressFn& progress) {
    ExportReport report;
    report.folder = folder;

    if (progress) progress(0.05f, "rendering loop");
    LoopPreview preview = prepareLoop(s);
    if (!preview.audio) {
        report.error = preview.error.empty() ? "could not load the loop" : preview.error;
        return report;
    }
    if (!acm::createDirectories(folder)) {
        report.error = "could not create " + folder;
        return report;
    }

    const std::string base = mpc::smartName(s.name.empty() ? acm::pathStem(s.sourcePath) : s.name);
    const auto& audio = *preview.audio;

    mpc::Program program;
    mpc::Sequence seq;
    seq.bpm = storedBpm(s.bpm);
    seq.bars = std::max(1, s.bars);
    seq.beatsPerBar = s.beatsPerBar;
    seq.loop = true;
    seq.trackProgram[1] = base;
    seq.trackName[1] = base;

    std::vector<std::string> taken;
    // Frames per sequencer tick at the stored tempo.
    const double framesPerTick = dsp::kMpcSampleRate * 60.0 / (seq.bpm * mpc::kTicksPerQuarter);
    const auto& slices = preview.slices;
    const int count = std::min<int>(static_cast<int>(slices.size()), mpc::kPads);

    for (int i = 0; i < count; ++i) {
        const std::int64_t start = slices[static_cast<std::size_t>(i)];
        const std::int64_t end = i + 1 < static_cast<int>(slices.size())
                               ? slices[static_cast<std::size_t>(i) + 1] : audio.frames();
        if (end <= start) continue;
        if (progress) progress(0.1f + 0.8f * static_cast<float>(i) / static_cast<float>(count),
                               "writing slice " + std::to_string(i + 1));

        auto piece = dsp::slice(audio, start, end);
        // Short fades at chop points only; the whole loop is left untouched.
        if (s.layout == LoopLayout::Chopped) {
            const auto fade = std::min<std::int64_t>(piece->frames() / 4, 66);   // ~1.5 ms
            for (int c = 0; c < piece->channels(); ++c) {
                float* d = piece->channelForWrite(c);
                for (std::int64_t k = 0; k < fade; ++k) {
                    const float g = static_cast<float>(k) / static_cast<float>(fade);
                    d[piece->frames() - 1 - k] *= g;
                }
            }
        }

        std::string name;
        if (count == 1) {
            name = mpc::uniqueName(base, taken);
        } else {
            char suffix[8];
            std::snprintf(suffix, sizeof(suffix), "-%02d", i + 1);
            name = mpc::uniqueName(mpc::smartName(base, mpc::kMaxNameLength - 3) + suffix, taken);
        }

        std::string err;
        if (!dsp::writeWav16(acm::pathJoin(folder, name + ".WAV"), *piece, &err)) {
            report.warnings.push_back(name + ".WAV: " + err);
            continue;
        }
        ++report.samplesWritten;

        auto& pad = program.pads[static_cast<std::size_t>(i)];
        pad.layers[0].name = name;
        pad.layers[0].playMode = mpc::PlayMode::OneShot;
        pad.voiceOverlap = s.monoVoices ? mpc::VoiceOverlap::Mono : mpc::VoiceOverlap::Poly;
        pad.muteGroup = s.layout == LoopLayout::Chopped ? s.muteGroup : 0;
        pad.decay = 0;
        pad.velocityToLevel = 0;   // plays at full level whatever the velocity

        mpc::NoteEvent e;
        e.track = 1;
        e.note = program.padNote[static_cast<std::size_t>(i)];
        e.velocity = 127;
        e.tick = static_cast<std::uint32_t>(std::llround(static_cast<double>(start) / framesPerTick));
        e.length = std::max(1, static_cast<int>(std::llround(static_cast<double>(end - start) / framesPerTick)));
        seq.events.push_back(e);
    }

    if (progress) progress(0.95f, "writing program and sequence");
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
