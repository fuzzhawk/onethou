#include "Program.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace onethou::mpc {

namespace {

constexpr std::size_t kHeaderSize = 0x18;
constexpr std::size_t kPadStride = 0xA4;
constexpr std::size_t kLayerStride = 0x18;
constexpr std::size_t kPadDataOffset = 0x60;    // within a pad block, after the four layers
constexpr std::size_t kMidiOffset = 0x2918;
constexpr std::size_t kNotePadOffset = 0x2958;
constexpr std::size_t kProgramChangeOffset = 0x29D8;
constexpr std::size_t kSliderOffset = 0x29D9;
constexpr std::size_t kSliderStride = 0x0D;

constexpr char kMagic[] = "MPC1000 PGM 1.00";

int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Writer {
    std::vector<std::uint8_t>& b;
    void u8(std::size_t at, int v) { b[at] = static_cast<std::uint8_t>(v & 0xFF); }
    void s8(std::size_t at, int v) { b[at] = static_cast<std::uint8_t>(static_cast<std::int8_t>(v)); }
    void u16(std::size_t at, int v) {
        b[at] = static_cast<std::uint8_t>(v & 0xFF);
        b[at + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
    }
    void text(std::size_t at, const std::string& s, std::size_t length) {
        for (std::size_t i = 0; i < length; ++i)
            b[at + i] = i < s.size() ? static_cast<std::uint8_t>(s[i]) : 0;
    }
};

struct Reader {
    const std::uint8_t* b;
    int u8(std::size_t at) const { return b[at]; }
    int s8(std::size_t at) const { return static_cast<std::int8_t>(b[at]); }
    int s16(std::size_t at) const {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8)));
    }
    std::string text(std::size_t at, std::size_t length) const {
        std::string s;
        for (std::size_t i = 0; i < length && b[at + i] != 0; ++i) s.push_back(static_cast<char>(b[at + i]));
        // The MPC pads with NULs, but some tools pad with spaces.
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    }
};

bool validNameChar(unsigned char c) {
    if (std::isalnum(c)) return true;
    return std::strchr(" !#$%&'()-@_{}", c) != nullptr && c != 0;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Folds the commonest Latin-1 letters (as UTF-8) to ASCII. Two-byte sequences
// starting C3 cover everything a sample name is likely to carry.
char foldLatin1(unsigned char second) {
    static const char* const table =
        // 0x80..0xBF after C3: ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÐÑÒÓÔÕÖ×ØÙÚÛÜÝÞß àáâãäåæçèéêëìíîïðñòóôõö÷øùúûüýþÿ
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo-ouuuuypy";
    if (second >= 0x80 && second <= 0xBF) return table[second - 0x80];
    return '_';
}

} // namespace

bool Pad::hasSamples() const {
    for (const auto& l : layers)
        if (!l.empty()) return true;
    return false;
}

const std::array<int, kPads>& defaultPadNotes() {
    static const std::array<int, kPads> notes = {
        37, 36, 42, 82, 40, 38, 46, 44, 48, 47, 45, 43, 49, 55, 51, 53,   // bank A
        54, 69, 81, 80, 65, 66, 76, 77, 56, 62, 63, 64, 73, 74, 71, 39,   // bank B
        52, 57, 58, 59, 60, 61, 67, 68, 70, 72, 75, 78, 79, 35, 41, 50,   // bank C
        83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98,   // bank D
    };
    return notes;
}

std::string padLabel(int pad) {
    if (pad < 0 || pad >= kPads) return "--";
    char text[8];
    std::snprintf(text, sizeof(text), "%c%02d", 'A' + pad / kPadsPerBank, pad % kPadsPerBank + 1);
    return text;
}

Program::Program() {
    padNote = defaultPadNotes();
    sliders[1].pad = 0;
}

std::array<int, 128> Program::notePadTable() const {
    std::array<int, 128> table;
    table.fill(kPads);   // 64 = unassigned
    for (int p = kPads - 1; p >= 0; --p) {
        const int note = padNote[static_cast<std::size_t>(p)];
        if (note >= 0 && note < 128) table[static_cast<std::size_t>(note)] = p;
    }
    return table;
}

int Program::padForNote(int note) const {
    if (note < 0 || note > 127) return -1;
    const int pad = notePadTable()[static_cast<std::size_t>(note)];
    return pad < kPads ? pad : -1;
}

void clampProgram(Program& program) {
    for (auto& pad : program.pads) {
        for (auto& l : pad.layers) {
            l.level = clampInt(l.level, 0, 100);
            l.rangeLower = clampInt(l.rangeLower, 0, 127);
            l.rangeUpper = clampInt(l.rangeUpper, l.rangeLower, 127);
            l.tuning = clampInt(l.tuning, -3600, 3600);
            if (l.name.size() > kMaxNameLength) l.name.resize(kMaxNameLength);
        }
        pad.muteGroup = clampInt(pad.muteGroup, 0, 32);
        pad.attack = clampInt(pad.attack, 0, 100);
        pad.decay = clampInt(pad.decay, 0, 100);
        pad.velocityToLevel = clampInt(pad.velocityToLevel, 0, 100);
        for (Filter* f : { &pad.filter1, &pad.filter2 }) {
            f->frequency = clampInt(f->frequency, 0, 100);
            f->resonance = clampInt(f->resonance, 0, 100);
            f->velocityToFrequency = clampInt(f->velocityToFrequency, 0, 100);
        }
        // Filter 1 has no "link" setting; only filter 2 can follow filter 1.
        if (pad.filter1.type == FilterType::Link) pad.filter1.type = FilterType::Off;
        pad.mixerLevel = clampInt(pad.mixerLevel, 0, 100);
        pad.mixerPan = clampInt(pad.mixerPan, 0, 100);
        pad.fxSendLevel = clampInt(pad.fxSendLevel, 0, 100);
    }
    for (auto& n : program.padNote) n = clampInt(n, 0, 127);
    program.midiProgramChange = clampInt(program.midiProgramChange, 0, 128);
    for (auto& s : program.sliders) {
        s.pad = clampInt(s.pad, 0, kPads - 1);
        s.tuneLow = clampInt(s.tuneLow, -120, 120);
        s.tuneHigh = clampInt(s.tuneHigh, s.tuneLow, 120);
        s.filterLow = clampInt(s.filterLow, -50, 50);
        s.filterHigh = clampInt(s.filterHigh, s.filterLow, 50);
        s.layerLow = clampInt(s.layerLow, 0, 127);
        s.layerHigh = clampInt(s.layerHigh, s.layerLow, 127);
        s.attackLow = clampInt(s.attackLow, 0, 100);
        s.attackHigh = clampInt(s.attackHigh, s.attackLow, 100);
        s.decayLow = clampInt(s.decayLow, 0, 100);
        s.decayHigh = clampInt(s.decayHigh, s.decayLow, 100);
    }
}

std::vector<std::uint8_t> writeProgram(const Program& source) {
    Program program = source;
    clampProgram(program);

    std::vector<std::uint8_t> bytes(kPgmFileSize, 0);
    Writer w{ bytes };

    w.u16(0x00, static_cast<int>(kPgmFileSize));
    w.text(0x04, kMagic, 16);

    for (int p = 0; p < kPads; ++p) {
        const Pad& pad = program.pads[static_cast<std::size_t>(p)];
        const std::size_t base = kHeaderSize + static_cast<std::size_t>(p) * kPadStride;

        for (int s = 0; s < kLayers; ++s) {
            const SampleLayer& l = pad.layers[static_cast<std::size_t>(s)];
            const std::size_t at = base + static_cast<std::size_t>(s) * kLayerStride;
            w.text(at + 0x00, sanitiseName(l.name), 16);
            w.u8(at + 0x11, l.level);
            w.u8(at + 0x12, l.rangeLower);
            w.u8(at + 0x13, l.rangeUpper);
            w.u16(at + 0x14, l.tuning);
            w.u8(at + 0x16, static_cast<int>(l.playMode));
        }

        const std::size_t at = base + kPadDataOffset;
        w.u8(at + 0x02, static_cast<int>(pad.voiceOverlap));
        w.u8(at + 0x03, pad.muteGroup);
        w.u8(at + 0x05, 1);                        // "unknown", always 1 in MPC-written files
        w.u8(at + 0x06, pad.attack);
        w.u8(at + 0x07, pad.decay);
        w.u8(at + 0x08, static_cast<int>(pad.decayMode));
        w.u8(at + 0x0B, pad.velocityToLevel);
        w.u8(at + 0x11, static_cast<int>(pad.filter1.type));
        w.u8(at + 0x12, pad.filter1.frequency);
        w.u8(at + 0x13, pad.filter1.resonance);
        w.u8(at + 0x18, pad.filter1.velocityToFrequency);
        w.u8(at + 0x19, static_cast<int>(pad.filter2.type));
        w.u8(at + 0x1A, pad.filter2.frequency);
        w.u8(at + 0x1B, pad.filter2.resonance);
        w.u8(at + 0x20, pad.filter2.velocityToFrequency);
        w.u8(at + 0x2F, pad.mixerLevel);
        w.u8(at + 0x30, pad.mixerPan);
        w.u8(at + 0x31, static_cast<int>(pad.output));
        w.u8(at + 0x32, static_cast<int>(pad.fxSend));
        w.u8(at + 0x33, pad.fxSendLevel);
        w.u8(at + 0x34, static_cast<int>(pad.filterAttenuation));
    }

    const auto notePad = program.notePadTable();
    for (int p = 0; p < kPads; ++p) w.u8(kMidiOffset + static_cast<std::size_t>(p), program.padNote[static_cast<std::size_t>(p)]);
    for (int n = 0; n < 128; ++n) w.u8(kNotePadOffset + static_cast<std::size_t>(n), notePad[static_cast<std::size_t>(n)]);
    w.u8(kProgramChangeOffset, program.midiProgramChange);

    for (int r = 0; r < 2; ++r) {
        const Slider& s = program.sliders[static_cast<std::size_t>(r)];
        const std::size_t at = kSliderOffset + static_cast<std::size_t>(r) * kSliderStride;
        w.u8(at + 0x0, s.pad);
        w.u8(at + 0x1, 1);                         // "unknown", always 1
        w.u8(at + 0x2, static_cast<int>(s.parameter));
        w.s8(at + 0x3, s.tuneLow);
        w.s8(at + 0x4, s.tuneHigh);
        w.s8(at + 0x5, s.filterLow);
        w.s8(at + 0x6, s.filterHigh);
        w.u8(at + 0x7, s.layerLow);
        w.u8(at + 0x8, s.layerHigh);
        w.u8(at + 0x9, s.attackLow);
        w.u8(at + 0xA, s.attackHigh);
        w.u8(at + 0xB, s.decayLow);
        w.u8(at + 0xC, s.decayHigh);
    }

    return bytes;
}

bool readProgram(const std::uint8_t* data, std::size_t size, Program& out, std::string* error) {
    if (!data || size < kPgmFileSize) {
        if (error) *error = "file is too short to be an MPC1000 program";
        return false;
    }
    if (std::memcmp(data + 4, "MPC1000 PGM", 11) != 0) {
        if (error) *error = "not an MPC1000 program (missing \"MPC1000 PGM\" header)";
        return false;
    }

    Reader r{ data };
    Program program;

    for (int p = 0; p < kPads; ++p) {
        Pad& pad = program.pads[static_cast<std::size_t>(p)];
        const std::size_t base = kHeaderSize + static_cast<std::size_t>(p) * kPadStride;

        for (int s = 0; s < kLayers; ++s) {
            SampleLayer& l = pad.layers[static_cast<std::size_t>(s)];
            const std::size_t at = base + static_cast<std::size_t>(s) * kLayerStride;
            l.name = r.text(at, 16);
            l.level = r.u8(at + 0x11);
            l.rangeLower = r.u8(at + 0x12);
            l.rangeUpper = r.u8(at + 0x13);
            l.tuning = r.s16(at + 0x14);
            l.playMode = r.u8(at + 0x16) ? PlayMode::NoteOn : PlayMode::OneShot;
        }

        const std::size_t at = base + kPadDataOffset;
        pad.voiceOverlap = r.u8(at + 0x02) ? VoiceOverlap::Mono : VoiceOverlap::Poly;
        pad.muteGroup = r.u8(at + 0x03);
        pad.attack = r.u8(at + 0x06);
        pad.decay = r.u8(at + 0x07);
        pad.decayMode = r.u8(at + 0x08) ? DecayMode::Start : DecayMode::End;
        pad.velocityToLevel = r.u8(at + 0x0B);
        pad.filter1.type = static_cast<FilterType>(std::min(r.u8(at + 0x11), 3));
        pad.filter1.frequency = r.u8(at + 0x12);
        pad.filter1.resonance = r.u8(at + 0x13);
        pad.filter1.velocityToFrequency = r.u8(at + 0x18);
        pad.filter2.type = static_cast<FilterType>(std::min(r.u8(at + 0x19), 4));
        pad.filter2.frequency = r.u8(at + 0x1A);
        pad.filter2.resonance = r.u8(at + 0x1B);
        pad.filter2.velocityToFrequency = r.u8(at + 0x20);
        pad.mixerLevel = r.u8(at + 0x2F);
        pad.mixerPan = r.u8(at + 0x30);
        pad.output = static_cast<Output>(std::min(r.u8(at + 0x31), 2));
        pad.fxSend = static_cast<FxSend>(std::min(r.u8(at + 0x32), 2));
        pad.fxSendLevel = r.u8(at + 0x33);
        pad.filterAttenuation = static_cast<Attenuation>(std::min(r.u8(at + 0x34), 2));
    }

    for (int p = 0; p < kPads; ++p) program.padNote[static_cast<std::size_t>(p)] = r.u8(kMidiOffset + static_cast<std::size_t>(p));
    program.midiProgramChange = r.u8(kProgramChangeOffset);

    for (int i = 0; i < 2; ++i) {
        Slider& s = program.sliders[static_cast<std::size_t>(i)];
        const std::size_t at = kSliderOffset + static_cast<std::size_t>(i) * kSliderStride;
        s.pad = r.u8(at + 0x0);
        s.parameter = static_cast<SliderParameter>(std::min(r.u8(at + 0x2), 4));
        s.tuneLow = r.s8(at + 0x3);
        s.tuneHigh = r.s8(at + 0x4);
        s.filterLow = r.s8(at + 0x5);
        s.filterHigh = r.s8(at + 0x6);
        s.layerLow = r.u8(at + 0x7);
        s.layerHigh = r.u8(at + 0x8);
        s.attackLow = r.u8(at + 0x9);
        s.attackHigh = r.u8(at + 0xA);
        s.decayLow = r.u8(at + 0xB);
        s.decayHigh = r.u8(at + 0xC);
    }

    clampProgram(program);
    out = program;
    return true;
}

std::string sanitiseName(const std::string& utf8Name, std::size_t maxLength) {
    std::string out;
    for (std::size_t i = 0; i < utf8Name.size() && out.size() < maxLength; ++i) {
        const auto c = static_cast<unsigned char>(utf8Name[i]);
        if (c < 0x80) {
            out.push_back(validNameChar(c) ? static_cast<char>(c) : '_');
        } else if (c == 0xC3 && i + 1 < utf8Name.size()) {
            const char folded = foldLatin1(static_cast<unsigned char>(utf8Name[i + 1]));
            out.push_back(validNameChar(static_cast<unsigned char>(folded)) ? folded : '_');
            ++i;
        } else if (c >= 0xC0) {
            // Start of any other multi-byte sequence: one placeholder for the
            // whole code point, then skip its continuation bytes.
            out.push_back('_');
            while (i + 1 < utf8Name.size()
                   && (static_cast<unsigned char>(utf8Name[i + 1]) & 0xC0) == 0x80)
                ++i;
        }
    }
    // Leading and trailing spaces are legal but invisible on the MPC's screen.
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out;
}

namespace {

bool isFiller(const std::string& lowerWord) {
    static const char* const kFiller[] = { "loop", "loops", "sample", "samples", "smp", "the", "and", "of", "a",
                                           "wav", "wave", "aif", "aiff", "mp3", "flac", "final", "copy", "new",
                                           "edit", "bounce", "bounced", "audio", "track", "stem", "one", "shot",
                                           "oneshot", "bpm", "version", "ver", "take", "mono", "stereo" };
    for (const char* f : kFiller)
        if (lowerWord == f) return true;
    return false;
}

bool isDigitWord(const std::string& w) {
    return !w.empty() && std::isdigit(static_cast<unsigned char>(w[0])) != 0;
}

bool isVowel(char c) {
    switch (std::tolower(static_cast<unsigned char>(c))) {
        case 'a': case 'e': case 'i': case 'o': case 'u': return true;
        default: return false;
    }
}

// Splits on separators, on letter/digit changes and on lower->Upper (camelCase).
std::vector<std::string> splitWords(const std::string& s) {
    std::vector<std::string> words;
    std::string cur;
    const auto flush = [&] {
        if (!cur.empty()) words.push_back(cur);
        cur.clear();
    };
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (!std::isalnum(c)) {
            flush();
            continue;
        }
        if (!cur.empty()) {
            const auto p = static_cast<unsigned char>(cur.back());
            const bool digitChange = (std::isdigit(p) != 0) != (std::isdigit(c) != 0);
            const bool camel = std::islower(p) && std::isupper(c);
            if (digitChange || camel) flush();
        }
        cur.push_back(static_cast<char>(c));
    }
    flush();
    return words;
}

std::string joinCamel(const std::vector<std::string>& words) {
    std::string out;
    for (std::size_t i = 0; i < words.size(); ++i) {
        std::string w = words[i];
        // Two numbers in a row would run together: keep them apart.
        if (i > 0 && isDigitWord(w) && isDigitWord(words[i - 1])) out.push_back('-');
        if (!w.empty()) w[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(w[0])));
        out += w;
    }
    return out;
}

std::size_t totalLength(const std::vector<std::string>& words) { return joinCamel(words).size(); }

} // namespace

std::string smartName(const std::string& utf8Name, std::size_t maxLength) {
    if (maxLength == 0) return {};
    const std::string clean = sanitiseName(utf8Name, 4096);
    if (clean.size() <= maxLength) return clean;

    std::vector<std::string> words = splitWords(clean);
    if (words.empty()) return clean.substr(0, maxLength);

    // 1. Filler words, as long as something is left.
    {
        std::vector<std::string> kept;
        for (const auto& w : words)
            if (!isFiller(lower(w))) kept.push_back(w);
        if (!kept.empty()) words = kept;
    }
    // Spaces between words read best when that fits.
    {
        std::string spaced;
        for (const auto& w : words) spaced += (spaced.empty() ? "" : " ") + w;
        if (spaced.size() <= maxLength) return spaced;
    }
    // 2. CamelCase.
    if (totalLength(words) <= maxLength) return joinCamel(words);

    // 3. Inner vowels out of the longest word, one at a time, then
    // 4. shorten the longest letter word, but not below 3 letters ("Drm").
    const auto squeeze = [&](std::vector<std::string>& w, std::size_t floor) {
        while (totalLength(w) > maxLength) {
            std::size_t best = w.size();
            for (std::size_t i = 0; i < w.size(); ++i) {
                if (isDigitWord(w[i])) continue;
                bool hasInnerVowel = false;
                for (std::size_t k = 1; k + 1 < w[i].size(); ++k) hasInnerVowel |= isVowel(w[i][k]);
                if (hasInnerVowel && (best == w.size() || w[i].size() > w[best].size())) best = i;
            }
            if (best == w.size()) break;
            for (std::size_t k = w[best].size() - 2; k >= 1; --k)
                if (isVowel(w[best][k])) {
                    w[best].erase(k, 1);
                    break;
                }
        }
        while (totalLength(w) > maxLength) {
            std::size_t best = w.size();
            for (std::size_t i = 0; i < w.size(); ++i)
                if (!isDigitWord(w[i]) && w[i].size() > floor && (best == w.size() || w[i].size() > w[best].size()))
                    best = i;
            if (best == w.size()) return;
            w[best].pop_back();
        }
    };
    // If that is not enough, drop a whole letter word from the end (keeping
    // the first word and the numbers, which tell similar files apart) and
    // start again from the full words.
    for (;;) {
        std::vector<std::string> attempt = words;
        squeeze(attempt, 3);
        if (totalLength(attempt) <= maxLength) {
            words = attempt;
            break;
        }
        std::size_t drop = words.size();
        for (std::size_t i = words.size(); i-- > 1;)
            if (!isDigitWord(words[i])) {
                drop = i;
                break;
            }
        if (drop == words.size()) {
            words = attempt;
            squeeze(words, 1);
            break;
        }
        words.erase(words.begin() + static_cast<std::ptrdiff_t>(drop));
    }
    // Still too long (several numbers): drop words from the front.
    while (words.size() > 1 && totalLength(words) > maxLength) words.erase(words.begin());

    // 5. Whatever is left.
    std::string out = joinCamel(words).substr(0, maxLength);
    while (!out.empty() && (out.back() == ' ' || out.back() == '-')) out.pop_back();
    return out.empty() ? clean.substr(0, maxLength) : out;
}

std::string uniqueName(const std::string& base, std::vector<std::string>& taken,
                       std::size_t maxLength) {
    std::string name = smartName(base, maxLength);
    if (name.empty()) name = smartName("SAMPLE", maxLength);

    const auto isTaken = [&](const std::string& candidate) {
        const std::string l = lower(candidate);
        for (const auto& t : taken)
            if (lower(t) == l) return true;
        return false;
    };

    std::string candidate = name;
    for (int n = 2; isTaken(candidate) && n < 100000; ++n) {
        // A short name has no room for the dash.
        const std::string suffix = (maxLength >= 10 ? "-" : "") + std::to_string(n);
        candidate = smartName(base.empty() ? name : base, maxLength - std::min(maxLength, suffix.size())) + suffix;
    }
    taken.push_back(candidate);
    return candidate;
}

} // namespace onethou::mpc
