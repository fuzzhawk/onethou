// Tests for the portable core. Plain asserts with a report, no framework.
#include "audio/AudioFile.h"
#include "core/FileIo.h"
#include "dsp/Render.h"
#include "dsp/Tempo.h"
#include "mpc/Program.h"
#include "mpc/Sequence.h"
#include "project/Kit.h"
#include "project/LoopExport.h"
#include "project/MultiLoop.h"
#include "project/Randomizer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace onethou;

namespace {

constexpr double kPi = 3.14159265358979323846;
int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        ++checks;                                                                        \
        if (!(cond)) {                                                                   \
            ++failures;                                                                  \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                                \
    } while (0)

#define CHECK_EQ(a, b)                                                                   \
    do {                                                                                 \
        ++checks;                                                                        \
        const auto va = (a);                                                             \
        const auto vb = (b);                                                             \
        if (!(va == vb)) {                                                               \
            ++failures;                                                                  \
            std::printf("  FAIL %s:%d  %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, \
                        #a, #b, static_cast<long long>(va), static_cast<long long>(vb)); \
        }                                                                                \
    } while (0)

int u8(const std::vector<std::uint8_t>& b, std::size_t at) { return b[at]; }
int s16(const std::vector<std::uint8_t>& b, std::size_t at) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8)));
}
std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t at) {
    return b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (static_cast<std::uint32_t>(b[at + 3]) << 24);
}

std::string tempDir() {
    const char* base = std::getenv("TMPDIR");
    std::string dir = std::string(base ? base : "/tmp") + "/onethou-tests";
    acm::createDirectories(dir);
    return dir;
}

// A click track: short decaying noise bursts every beat, accent on the bar.
std::shared_ptr<acm::SampleBuffer> clickLoop(double bpm, int beats, double rate = 44100.0) {
    const double seconds = 60.0 / bpm * beats;
    const auto frames = static_cast<std::int64_t>(std::llround(seconds * rate));
    auto b = std::make_shared<acm::SampleBuffer>(1, frames, rate);
    float* d = b->channelForWrite(0);
    std::uint32_t r = 1;
    for (int beat = 0; beat < beats; ++beat) {
        const auto at = static_cast<std::int64_t>(std::llround(beat * 60.0 / bpm * rate));
        const float amp = beat % 4 == 0 ? 0.9f : 0.5f;
        for (int i = 0; i < 2000 && at + i < frames; ++i) {
            r = r * 1664525u + 1013904223u;
            const float n = static_cast<float>(r >> 8) / 8388608.0f - 1.0f;
            d[at + i] += amp * n * std::exp(-i / 300.0f);
        }
        // Off-beat hat, quieter.
        const auto off = at + static_cast<std::int64_t>(30.0 / bpm * rate);
        for (int i = 0; i < 600 && off + i < frames; ++i) {
            r = r * 1664525u + 1013904223u;
            const float n = static_cast<float>(r >> 8) / 8388608.0f - 1.0f;
            d[off + i] += 0.2f * n * std::exp(-i / 80.0f);
        }
    }
    return b;
}

void testProgramLayout() {
    std::printf("program layout\n");
    mpc::Program p;
    auto& pad = p.pads[5];
    pad.layers[2].name = "SNARE 01";
    pad.layers[2].level = 77;
    pad.layers[2].rangeLower = 10;
    pad.layers[2].rangeUpper = 99;
    pad.layers[2].tuning = -1250;
    pad.layers[2].playMode = mpc::PlayMode::NoteOn;
    pad.voiceOverlap = mpc::VoiceOverlap::Mono;
    pad.muteGroup = 7;
    pad.attack = 11;
    pad.decay = 22;
    pad.decayMode = mpc::DecayMode::Start;
    pad.velocityToLevel = 33;
    pad.filter1 = { mpc::FilterType::Bandpass, 44, 55, 66 };
    pad.filter2 = { mpc::FilterType::Link, 12, 13, 14 };
    pad.mixerLevel = 88;
    pad.mixerPan = 20;
    pad.output = mpc::Output::Out34;
    pad.fxSend = mpc::FxSend::Fx2;
    pad.fxSendLevel = 45;
    pad.filterAttenuation = mpc::Attenuation::Minus12;
    p.midiProgramChange = 9;
    p.sliders[1].pad = 5;
    p.sliders[1].parameter = mpc::SliderParameter::Filter;
    p.sliders[1].tuneLow = -100;

    const auto b = mpc::writeProgram(p);
    CHECK_EQ(b.size(), mpc::kPgmFileSize);
    CHECK_EQ(b.size(), static_cast<std::size_t>(10756));
    CHECK_EQ(u8(b, 0) | (u8(b, 1) << 8), 0x2A04);
    CHECK(std::memcmp(&b[4], "MPC1000 PGM 1.00", 16) == 0);

    // Offsets as the spec gives them, measured from the end of the 0x18 header.
    const std::size_t padBase = 0x18 + 5 * 0xA4;
    const std::size_t layer = padBase + 2 * 0x18;
    CHECK(std::memcmp(&b[layer], "SNARE 01\0\0\0\0\0\0\0\0", 16) == 0);
    CHECK_EQ(u8(b, layer + 0x11), 77);
    CHECK_EQ(u8(b, layer + 0x12), 10);
    CHECK_EQ(u8(b, layer + 0x13), 99);
    CHECK_EQ(s16(b, layer + 0x14), -1250);
    CHECK_EQ(u8(b, layer + 0x16), 1);
    const std::size_t pd = padBase + 0x60;
    CHECK_EQ(u8(b, pd + 0x02), 1);
    CHECK_EQ(u8(b, pd + 0x03), 7);
    CHECK_EQ(u8(b, pd + 0x05), 1);
    CHECK_EQ(u8(b, pd + 0x06), 11);
    CHECK_EQ(u8(b, pd + 0x07), 22);
    CHECK_EQ(u8(b, pd + 0x08), 1);
    CHECK_EQ(u8(b, pd + 0x0B), 33);
    CHECK_EQ(u8(b, pd + 0x11), 2);
    CHECK_EQ(u8(b, pd + 0x12), 44);
    CHECK_EQ(u8(b, pd + 0x13), 55);
    CHECK_EQ(u8(b, pd + 0x18), 66);
    CHECK_EQ(u8(b, pd + 0x19), 4);
    CHECK_EQ(u8(b, pd + 0x1A), 12);
    CHECK_EQ(u8(b, pd + 0x1B), 13);
    CHECK_EQ(u8(b, pd + 0x20), 14);
    CHECK_EQ(u8(b, pd + 0x2F), 88);
    CHECK_EQ(u8(b, pd + 0x30), 20);
    CHECK_EQ(u8(b, pd + 0x31), 2);
    CHECK_EQ(u8(b, pd + 0x32), 2);
    CHECK_EQ(u8(b, pd + 0x33), 45);
    CHECK_EQ(u8(b, pd + 0x34), 2);

    // MIDI tables.
    CHECK_EQ(u8(b, 0x2918 + 0), 37);              // A01 -> 37
    CHECK_EQ(u8(b, 0x2918 + 1), 36);
    CHECK_EQ(u8(b, 0x2958 + 37), 0);              // note 37 -> pad 0
    CHECK_EQ(u8(b, 0x2958 + 0), 64);              // unassigned
    CHECK_EQ(u8(b, 0x29D8), 9);
    // Slider 1.
    CHECK_EQ(u8(b, 0x29D9 + 0x0D + 0), 5);
    CHECK_EQ(u8(b, 0x29D9 + 0x0D + 1), 1);
    CHECK_EQ(u8(b, 0x29D9 + 0x0D + 2), 1);
    CHECK_EQ(static_cast<std::int8_t>(b[0x29D9 + 0x0D + 3]), -100);
    // Footer is zero.
    for (std::size_t i = 0x29F3; i < 0x2A04; ++i) CHECK_EQ(u8(b, i), 0);

    // Round trip.
    mpc::Program back;
    std::string error;
    CHECK(mpc::readProgram(b.data(), b.size(), back, &error));
    CHECK(mpc::writeProgram(back) == b);
    CHECK(back.pads[5].layers[2].name == "SNARE 01");
    CHECK_EQ(back.pads[5].layers[2].tuning, -1250);
    CHECK_EQ(back.padForNote(37), 0);
    CHECK_EQ(back.padForNote(0), -1);
}

void testLowNotes() {
    std::printf("low notes (below the MPC's own 35-98)\n");
    mpc::Program p;
    for (int i = 0; i < mpc::kPads; ++i) p.padNote[static_cast<std::size_t>(i)] = i;   // 0..63
    const auto b = mpc::writeProgram(p);
    CHECK_EQ(u8(b, 0x2918 + 0), 0);
    CHECK_EQ(u8(b, 0x2918 + 12), 12);
    CHECK_EQ(u8(b, 0x2958 + 0), 0);     // note 0 -> pad A01
    CHECK_EQ(u8(b, 0x2958 + 5), 5);
    CHECK_EQ(u8(b, 0x2958 + 100), 64);  // unused
    mpc::Program back;
    CHECK(mpc::readProgram(b.data(), b.size(), back));
    CHECK_EQ(back.padNote[0], 0);
    CHECK_EQ(back.padForNote(3), 3);
}

void testNames() {
    std::printf("names\n");
    CHECK(mpc::sanitiseName("kick.hard+808 [vinyl]") == "kick_hard_808 _v");
    CHECK(mpc::sanitiseName("Caf\xC3\xA9 snare") == "Cafe snare");
    CHECK(mpc::sanitiseName("a very long sample name indeed").size() == 16);
    std::vector<std::string> taken;
    CHECK(mpc::uniqueName("Kick", taken) == "Kick");
    CHECK(mpc::uniqueName("KICK", taken) == "KICK-2");
    CHECK(mpc::uniqueName("sixteen chars xx", taken) == "sixteen chars xx");
    CHECK(mpc::uniqueName("sixteen chars xx", taken).size() <= 16);
    CHECK(mpc::padLabel(0) == "A01");
    CHECK(mpc::padLabel(63) == "D16");
}

void testSequence() {
    std::printf("sequence\n");
    mpc::Sequence s;
    s.bpm = 93.37;
    s.bars = 8;
    s.trackProgram[1] = "MYLOOP";
    s.events.push_back({ 0, 1, 37, 127, 3072 });
    s.events.push_back({ 5000, 1, 36, 100, 10 });   // past the end: dropped
    const auto b = mpc::writeSequence(s);

    CHECK_EQ(u32(b, 0), static_cast<std::uint32_t>(b.size()));
    CHECK(std::memcmp(&b[4], "MPC1000 SEQ 4.40", 16) == 0);
    CHECK_EQ(u8(b, 0x1C), 8);
    CHECK_EQ(u8(b, 0x20) | (u8(b, 0x21) << 8), 934);
    // Bar table: 9 entries for 8 bars, the 0x60 meter byte, then zero.
    CHECK_EQ(u32(b, 0x30), 0x60000000u);
    CHECK_EQ(u32(b, 0x34), 0x60000180u);
    CHECK_EQ(u32(b, 0x30 + 8 * 4), 0x60000C00u);
    CHECK_EQ(u32(b, 0x30 + 9 * 4), 0u);
    // Track 1 entry.
    CHECK(std::memcmp(&b[0x1000], "Track01", 7) == 0);
    CHECK(std::memcmp(&b[0x1011], "MYLOOP", 6) == 0);
    CHECK(std::memcmp(&b[0x1030], "Track02", 7) == 0);
    // Events: tempo record, one note, terminator.
    CHECK_EQ(u8(b, 0x1C10 + 5), 0x81);
    CHECK_EQ(u32(b, 0x1C20), 0u);
    CHECK_EQ(u8(b, 0x1C24), 1);
    CHECK_EQ(u8(b, 0x1C25), 0x90);
    CHECK_EQ(u8(b, 0x1C26), 37);
    CHECK_EQ(u8(b, 0x1C27), 127);
    CHECK_EQ(u8(b, 0x1C28) | (u8(b, 0x1C29) << 8), 3072);
    CHECK_EQ(u32(b, 0x1C30), 0x7FFFFFFFu);
    CHECK_EQ(b.size(), static_cast<std::size_t>(0x1C40));

    mpc::Sequence back;
    CHECK(mpc::readSequence(b.data(), b.size(), back));
    CHECK_EQ(back.bars, 8);
    CHECK(std::abs(back.bpm - 93.4) < 1e-9);
    CHECK_EQ(back.beatsPerBar, 4);
    CHECK_EQ(back.events.size(), static_cast<std::size_t>(1));
    CHECK(back.trackProgram[1] == "MYLOOP");
}

void testRealSequenceIfPresent() {
    // Run with ONETHOU_SEQ_SAMPLE=path/to/real.SEQ to check the reader against
    // a file saved by an MPC.
    const char* path = std::getenv("ONETHOU_SEQ_SAMPLE");
    if (!path) return;
    std::printf("real sequence %s\n", path);
    std::vector<std::uint8_t> bytes;
    CHECK(acm::readFileBytes(path, bytes));
    mpc::Sequence s;
    CHECK(mpc::readSequence(bytes.data(), bytes.size(), s));
    std::printf("  bars %d  bpm %.1f  beats/bar %d  events %zu  track1 \"%s\" / \"%s\"\n", s.bars, s.bpm,
                s.beatsPerBar, s.events.size(), s.trackName[1].c_str(), s.trackProgram[1].c_str());
    CHECK(!s.events.empty());
}

void testResample() {
    std::printf("resample\n");
    // 1 kHz sine at 48k -> 44.1k keeps frequency and level.
    const double rate = 48000.0;
    acm::SampleBuffer src(1, 48000, rate);
    for (int i = 0; i < 48000; ++i) src.channelForWrite(0)[i] = 0.5f * static_cast<float>(std::sin(2 * kPi * 1000.0 * i / rate));
    auto out = dsp::resampleSinc(src, 44100.0);
    CHECK(out != nullptr);
    CHECK_EQ(out->frames(), static_cast<std::int64_t>(44100));
    // Compare a stretch in the middle against the ideal sine.
    double err = 0.0;
    for (int i = 1000; i < 43000; ++i) {
        const double ideal = 0.5 * std::sin(2 * kPi * 1000.0 * i / 44100.0);
        err = std::max(err, std::abs(out->channel(0)[i] - ideal));
    }
    std::printf("  max error %.6f\n", err);
    CHECK(err < 0.002);

    // A 20 kHz tone at 96k must be removed when going to 44.1k (it would alias to 24.1k->20k).
    acm::SampleBuffer hi(1, 96000, 96000.0);
    for (int i = 0; i < 96000; ++i) hi.channelForWrite(0)[i] = static_cast<float>(std::sin(2 * kPi * 23000.0 * i / 96000.0));
    auto down = dsp::resampleSinc(hi, 44100.0);
    double peak = 0.0;
    for (std::int64_t i = 2000; i < down->frames() - 2000; ++i) peak = std::max(peak, static_cast<double>(std::abs(down->channel(0)[i])));
    std::printf("  23 kHz residue after downsampling %.5f\n", peak);
    CHECK(peak < 0.01);
}

void testRender() {
    std::printf("render\n");
    acm::SampleBuffer src(2, 48000, 48000.0);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 48000; ++i) src.channelForWrite(c)[i] = (i >= 12000 ? 0.25f : 0.0f) * (c ? -1.0f : 1.0f);
    dsp::RenderSettings r;
    r.trimStart = 6000;
    r.trimEnd = 30000;
    r.normalise = true;
    r.normaliseDb = 0.0f;
    r.fadeOutMs = 0.0f;
    auto out = dsp::renderForMpc(src, r);
    CHECK(out != nullptr);
    CHECK_EQ(out->channels(), 2);
    CHECK(std::abs(out->sampleRate() - 44100.0) < 1e-9);
    CHECK(std::abs(out->frames() - 22050) <= 1);
    CHECK(std::abs(dsp::peakOf(*out) - 1.0f) < 0.06f);   // sinc overshoot at the step

    r.forceMono = true;
    auto mono = dsp::renderForMpc(src, r);
    CHECK_EQ(mono->channels(), 1);

    const auto wav = dsp::encodeWav16(*out);
    CHECK_EQ(wav.size(), static_cast<std::size_t>(44 + out->frames() * 4));
    std::string err;
    auto decoded = acm::audiofile::decode(wav.data(), wav.size(), "x.wav", &err);
    CHECK(decoded != nullptr);
    CHECK_EQ(decoded->channels(), 2);
    CHECK(std::abs(decoded->sampleRate() - 44100.0) < 1e-9);
}

void testTempo() {
    std::printf("tempo\n");
    struct Case { double bpm; int beats; };
    for (Case c : { Case{ 90.0, 16 }, Case{ 120.0, 16 }, Case{ 174.0, 32 }, Case{ 93.37, 8 }, Case{ 140.0, 16 } }) {
        auto loop = clickLoop(c.bpm, c.beats);
        auto t = dsp::estimateTempo(*loop, "loop.wav");
        std::printf("  %.2f bpm %d beats -> %.2f bpm, %d bars (%s, onsets %.1f, conf %.2f)\n",
                    c.bpm, c.beats, t.bpm, t.bars, t.source.c_str(), t.onsetBpm, t.confidence);
        CHECK(std::abs(t.bpm - c.bpm) < 0.5);
        CHECK_EQ(t.bars, c.beats / 4);
    }
    auto named = clickLoop(100.0, 16);
    auto t = dsp::estimateTempo(*named, "drums_100bpm.wav");
    CHECK(t.source == "file name");
    CHECK_EQ(t.bars, 4);

    auto slices = dsp::detectTransients(*clickLoop(120.0, 8), 16, 0.5f);
    std::printf("  transients found: %zu\n", slices.size());
    CHECK(slices.size() >= 8);
    CHECK_EQ(slices.front(), static_cast<std::int64_t>(0));
}

void testLoopExport() {
    std::printf("loop export\n");
    const std::string dir = tempDir();
    auto loop = clickLoop(96.0, 16, 48000.0);
    const std::string src = dir + "/beat.wav";
    CHECK(acm::audiofile::writeWav(src, *loop, acm::audiofile::WavFormat::Pcm24));

    project::LoopExportSettings s;
    s.sourcePath = src;
    s.name = "BEAT96";
    s.bpm = 96.0;
    s.bars = 4;
    s.render.normalise = true;
    s.render.fadeOutMs = 0.0f;

    auto report = project::exportLoop(s, dir + "/whole");
    CHECK(report.ok);
    CHECK_EQ(report.samplesWritten, 1);
    std::vector<std::uint8_t> seqBytes;
    CHECK(acm::readFileBytes(dir + "/whole/BEAT96.SEQ", seqBytes));
    mpc::Sequence seq;
    CHECK(mpc::readSequence(seqBytes.data(), seqBytes.size(), seq));
    CHECK_EQ(seq.events.size(), static_cast<std::size_t>(1));
    if (!seq.events.empty()) CHECK_EQ(seq.events[0].note, 37);
    if (!report.ok) std::printf("  export error: %s\n", report.error.c_str());
    // The rendered loop lasts exactly 4 bars at 96 bpm: 10 s.
    auto wav = acm::audiofile::load(dir + "/whole/BEAT96.WAV");
    CHECK(wav != nullptr);
    if (wav) CHECK_EQ(wav->frames(), static_cast<std::int64_t>(441000));

    s.layout = project::LoopLayout::Chopped;
    s.sliceMethod = project::SliceMethod::Equal;
    s.sliceCount = 16;
    report = project::exportLoop(s, dir + "/chop");
    CHECK(report.ok);
    CHECK_EQ(report.samplesWritten, 16);
    CHECK(acm::readFileBytes(dir + "/chop/BEAT96.SEQ", seqBytes));
    CHECK(mpc::readSequence(seqBytes.data(), seqBytes.size(), seq));
    CHECK_EQ(seq.events.size(), static_cast<std::size_t>(16));
    // Sixteen equal slices of four bars land on every quarter note (96 ticks),
    // give or take the zero-crossing snap.
    if (seq.events.size() == 16)
        for (int i = 0; i < 16; ++i) CHECK(std::abs(static_cast<int>(seq.events[static_cast<std::size_t>(i)].tick) - i * 96) <= 1);
    std::vector<std::uint8_t> pgm;
    CHECK(acm::readFileBytes(dir + "/chop/BEAT96.PGM", pgm));
    mpc::Program p;
    CHECK(mpc::readProgram(pgm.data(), pgm.size(), p));
    CHECK(p.pads[0].layers[0].name == "BEAT96-01");
    CHECK(p.pads[15].layers[0].name == "BEAT96-16");
}

void testSmartNames() {
    std::printf("smart names\n");
    // Fits already: only sanitised.
    CHECK(mpc::smartName("Kick 01") == "Kick 01");
    CHECK(mpc::smartName("Kick 01", 7) == "Kick 01");
    // Filler words go first.
    CHECK(mpc::smartName("Kick Loop 120", 7) == "Kick120");
    CHECK(mpc::smartName("funky_drum_loop_final_copy") == "funky drum");
    // Vowels, then trimming, but the numbers survive.
    CHECK(mpc::smartName("Snare Hard Room 03", 7).find("03") != std::string::npos);
    CHECK(mpc::smartName("Snare Hard Room 03", 7).size() >= 6);
    CHECK(mpc::smartName("Ambient Texture Pad", 16) == "Ambient Txtr Pad" || mpc::smartName("Ambient Texture Pad", 16).size() <= 16);
    // Never over the limit, never empty, never leading/trailing junk.
    const char* names[] = { "a_very_long_filename_with_lots_of_parts_2024_v2", "12345678901234567890", "____",
                            "Bassline (Dm) 90bpm take 3", "x", "ÜberSynth Lead – Final Mix" };
    for (const char* n : names)
        for (std::size_t m : { 16u, 13u, 7u, 3u }) {
            const auto out = mpc::smartName(n, m);
            CHECK(out.size() <= m);
            CHECK(!out.empty());
            CHECK(out == mpc::sanitiseName(out, m));
        }
    // Unique 7-character names get a bare number.
    std::vector<std::string> taken;
    const auto a = mpc::uniqueName("Drums A", taken, 7);
    const auto b = mpc::uniqueName("Drums A", taken, 7);
    CHECK(a == "Drums A");
    CHECK(b.size() <= 7 && b != a && b.back() == '2');

    // The sequence keeps track names to 7 and unique.
    mpc::Sequence seq;
    seq.trackName[1] = "Long Drum Loop Name";
    seq.trackName[2] = "Long Drum Loop Name";
    seq.trackProgram[1] = "A Program Name That Is Too Long";
    const auto bytes = mpc::writeSequence(seq);
    mpc::Sequence back;
    CHECK(mpc::readSequence(bytes.data(), bytes.size(), back));
    CHECK(back.trackName[1].size() <= 7);
    CHECK(back.trackName[2].size() <= 7);
    CHECK(back.trackName[1] != back.trackName[2]);
    CHECK(back.trackName[3] == "Track03");
    CHECK(back.trackProgram[1].size() <= 16);
    // The program link byte: set where a program is named, OFF elsewhere.
    CHECK_EQ(static_cast<int>(bytes[0xFD0 + 1 * 0x30 + 0x22]), 0x01);
    CHECK_EQ(static_cast<int>(bytes[0xFD0 + 2 * 0x30 + 0x22]), 0xFF);
    std::printf("  e.g. %s / %s / %s\n", back.trackName[1].c_str(), back.trackName[2].c_str(), back.trackProgram[1].c_str());
}

void testLiveLoops() {
    std::printf("live loops\n");
    const std::string dir = tempDir() + "/live";
    acm::createDirectories(dir);
    acm::audiofile::writeWav(dir + "/drums.wav", *clickLoop(100.0, 8));    // 2 bars at 100
    acm::audiofile::writeWav(dir + "/bass.wav", *clickLoop(98.0, 16));     // 4 bars at 98
    acm::audiofile::writeWav(dir + "/keys.wav", *clickLoop(100.0, 12));    // 3 bars

    project::LiveLoopSettings s;
    s.name = "JAM";
    s.bpm = 100.0;
    s.loops = { { dir + "/drums.wav", "", 2, 100.0 }, { dir + "/bass.wav", "", 4, 98.0 }, { dir + "/keys.wav", "", 3, 100.0 } };
    CHECK_EQ(project::liveSequenceBars(s), 12);
    // A one-shot on a free pad, and one asking for a loop's pad.
    {
        project::LiveOneShot shot;
        shot.pad = 16;
        shot.settings.muteGroup = 3;
        shot.settings.layers[0].tuning = -120;
        shot.sources[0].path = dir + "/drums.wav";
        shot.sources[0].mpcName = "My Snare Hit Hard";
        s.oneShots.push_back(shot);
        shot.pad = 1;
        s.oneShots.push_back(shot);
        CHECK(project::isLoopPad(s, 2) && !project::isLoopPad(s, 3));
        CHECK_EQ(project::freeLivePad(s, 1), 17);   // B01 is taken, B02 is next
        CHECK_EQ(project::freeLivePad(s, 5), 5);
    }
    auto report = project::exportLiveLoops(s, dir + "/out");
    CHECK(report.ok);
    CHECK_EQ(report.samplesWritten, 4);
    CHECK_EQ(static_cast<int>(report.warnings.size()), 1);   // the one-shot on A02
    {
        std::vector<std::uint8_t> pgmBytes;
        CHECK(acm::readFileBytes(dir + "/out/JAM.PGM", pgmBytes));
        mpc::Program pgm;
        CHECK(mpc::readProgram(pgmBytes.data(), pgmBytes.size(), pgm));
        CHECK_EQ(pgm.pads[16].muteGroup, 3);
        CHECK_EQ(pgm.pads[16].layers[0].tuning, -120);
        CHECK(!pgm.pads[16].layers[0].name.empty() && pgm.pads[16].layers[0].name.size() <= 16);
        CHECK(pgm.pads[1].layers[0].name == "bass");
        CHECK(acm::fileExists(dir + "/out/" + pgm.pads[16].layers[0].name + ".WAV"));
    }

    std::vector<std::uint8_t> bytes;
    CHECK(acm::readFileBytes(dir + "/out/JAM.SEQ", bytes));
    mpc::Sequence seq;
    CHECK(mpc::readSequence(bytes.data(), bytes.size(), seq));
    CHECK_EQ(seq.bars, 12);
    CHECK(seq.trackProgram[1] == "JAM" && seq.trackProgram[3] == "JAM");
    CHECK(seq.trackName[2] == "bass");
    int perTrack[4] = {};
    for (const auto& e : seq.events) {
        if (e.track >= 1 && e.track <= 3) ++perTrack[e.track];
        if (e.track == 2) CHECK_EQ(e.note, 36);   // pad A02's note
    }
    CHECK_EQ(perTrack[1], 6);   // 12 bars / 2
    CHECK_EQ(perTrack[2], 3);   // 12 / 4
    CHECK_EQ(perTrack[3], 4);   // 12 / 3
    auto wav = acm::audiofile::load(dir + "/out/bass.WAV");
    CHECK(wav != nullptr);
    if (wav) CHECK_EQ(wav->frames(), static_cast<std::int64_t>(4 * 4 * 60 * 44100 / 100));   // exactly 4 bars at 100
}

void testKitAndRandomizer() {
    std::printf("kit + randomizer\n");
    const std::string dir = tempDir() + "/kit";
    acm::createDirectories(dir + "/kicks");
    acm::createDirectories(dir + "/snares/more");
    for (int i = 0; i < 3; ++i) {
        auto b = clickLoop(120.0, 1);
        acm::audiofile::writeWav(dir + "/kicks/kick " + std::to_string(i) + ".wav", *b);
        acm::audiofile::writeWav(dir + "/snares/more/snare" + std::to_string(i) + ".wav", *b);
    }

    project::Kit kit;
    kit.name = "MY KIT";
    kit.assign(0, dir + "/kicks/kick 0.wav");
    kit.assign(0, dir + "/kicks/kick 1.wav");
    kit.program.pads[0].muteGroup = 3;
    const std::string kitPath = dir + "/my.1kit";
    CHECK(project::saveKit(kitPath, kit));
    project::Kit loaded;
    CHECK(project::loadKit(kitPath, loaded));
    CHECK(loaded.sources[0][1].path == kit.sources[0][1].path);
    CHECK_EQ(loaded.program.pads[0].muteGroup, 3);

    auto report = project::exportKit(loaded, dir + "/out");
    CHECK(report.ok);
    CHECK_EQ(report.samplesWritten, 2);
    CHECK(acm::fileExists(dir + "/out/MY KIT.PGM"));
    CHECK(acm::fileExists(dir + "/out/kick 0.WAV"));

    project::Kit imported;
    CHECK(project::importPgm(dir + "/out/MY KIT.PGM", imported));
    CHECK(acm::pathLeaf(imported.sources[0][0].path) == "kick 0.WAV" && acm::fileExists(imported.sources[0][0].path));
    CHECK_EQ(imported.program.pads[0].muteGroup, 3);

    project::RandomizerSettings rs;
    rs.pads[0].folder = dir + "/kicks";
    rs.pads[1].folder = dir + "/snares";
    rs.programCount = 5;
    rs.namePrefix = "RND";
    rs.seed = 42;
    rs.templateKit.program.pads[1].muteGroup = 2;
    CHECK_EQ(project::collectAudioFiles(dir + "/snares", true).size(), static_cast<std::size_t>(3));
    CHECK_EQ(project::collectAudioFiles(dir + "/snares", false).size(), static_cast<std::size_t>(0));
    auto kits = project::generateRandomKits(rs);
    CHECK_EQ(kits.size(), static_cast<std::size_t>(5));
    // The first three programs use three different kicks (deck, no repeats).
    if (kits.size() == 5) {
        CHECK(kits[0].sources[0][0].path != kits[1].sources[0][0].path);
        CHECK(kits[1].sources[0][0].path != kits[2].sources[0][0].path);
        CHECK(kits[0].sources[0][0].path != kits[2].sources[0][0].path);
        CHECK_EQ(kits[3].program.pads[1].muteGroup, 2);
        CHECK(kits[0].name == "RND001");
    }
    report = project::exportRandomKits(rs, dir + "/random");
    CHECK(report.ok);
    CHECK_EQ(report.programsWritten, 5);
    CHECK_EQ(report.samplesWritten, 6);   // each file written once
    CHECK(acm::fileExists(dir + "/random/RND005.PGM"));
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    testProgramLayout();
    testLowNotes();
    testNames();
    testSequence();
    testRealSequenceIfPresent();
    testResample();
    testRender();
    testTempo();
    testLoopExport();
    testSmartNames();
    testLiveLoops();
    testKitAndRandomizer();
    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
