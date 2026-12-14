// The MPC1000 program (.PGM), version 1.00.
//
// Every field the file holds is modelled here, laid out as the Stephen Norum
// spec describes it (docs/PGM_FORMAT.md). The file is a fixed 10,756 bytes:
//
//   0x0000  header (24 bytes)
//   0x0018  64 pads x 0xA4 bytes: four 0x18-byte sample layers, then 0x44 bytes
//           of pad settings
//   0x2918  MIDI: pad -> note (64), note -> pad (128), program change (1)
//   0x29D9  two sliders x 13 bytes
//   0x29F3  17 bytes of padding
//
// Both the stock Akai OS and JJOS read this format, so nothing JJOS-only is
// written. Anything the spec calls "unknown" is written with the value the MPC
// itself writes.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace onethou::mpc {

inline constexpr int kPads = 64;
inline constexpr int kLayers = 4;
inline constexpr int kPadsPerBank = 16;
inline constexpr std::size_t kPgmFileSize = 0x2A04;
inline constexpr int kMaxNameLength = 16;

enum class PlayMode : std::uint8_t { OneShot = 0, NoteOn = 1 };
enum class VoiceOverlap : std::uint8_t { Poly = 0, Mono = 1 };
enum class DecayMode : std::uint8_t { End = 0, Start = 1 };
enum class FilterType : std::uint8_t { Off = 0, Lowpass = 1, Bandpass = 2, Highpass = 3, Link = 4 };
enum class Output : std::uint8_t { Stereo = 0, Out12 = 1, Out34 = 2 };
enum class FxSend : std::uint8_t { Off = 0, Fx1 = 1, Fx2 = 2 };
enum class Attenuation : std::uint8_t { Zero = 0, Minus6 = 1, Minus12 = 2 };
enum class SliderParameter : std::uint8_t { Tune = 0, Filter = 1, Layer = 2, Attack = 3, Decay = 4 };

struct SampleLayer {
    std::string name;            // without extension; empty = no sample
    int level = 100;             // 0..100
    int rangeLower = 0;          // velocity range, 0..127
    int rangeUpper = 127;
    int tuning = 0;              // cents, -3600..3600
    PlayMode playMode = PlayMode::OneShot;

    bool empty() const { return name.empty(); }
};

struct Filter {
    FilterType type = FilterType::Off;
    int frequency = 100;         // 0..100
    int resonance = 0;           // 0..100
    int velocityToFrequency = 0; // 0..100
};

struct Pad {
    std::array<SampleLayer, kLayers> layers;

    VoiceOverlap voiceOverlap = VoiceOverlap::Poly;
    int muteGroup = 0;           // 0 = off, 1..32
    int attack = 0;              // 0..100
    int decay = 5;               // 0..100
    DecayMode decayMode = DecayMode::End;
    int velocityToLevel = 100;   // 0..100

    Filter filter1;
    Filter filter2;

    int mixerLevel = 100;        // 0..100
    int mixerPan = 50;           // 0..100, 50 = centre
    Output output = Output::Stereo;
    FxSend fxSend = FxSend::Off;
    int fxSendLevel = 0;         // 0..100
    Attenuation filterAttenuation = Attenuation::Zero;

    bool hasSamples() const;
};

struct Slider {
    int pad = 0;                 // 0..63
    SliderParameter parameter = SliderParameter::Tune;
    int tuneLow = -120, tuneHigh = 120;
    int filterLow = -50, filterHigh = 50;
    int layerLow = 0, layerHigh = 127;
    int attackLow = 0, attackHigh = 100;
    int decayLow = 0, decayHigh = 100;
};

struct Program {
    std::array<Pad, kPads> pads;
    std::array<int, kPads> padNote{};   // MIDI note each pad sends/answers to
    int midiProgramChange = 0;          // 0 = off, 1..128
    std::array<Slider, 2> sliders;

    Program();

    // The note -> pad table the file also stores, derived from padNote. A note
    // two pads share goes to the lower pad, which is what the MPC does.
    std::array<int, 128> notePadTable() const;

    // Pad that answers to `note`, or -1.
    int padForNote(int note) const;
};

// The MPC1000's factory pad -> note assignment (A01 = 37, A02 = 36, ...).
const std::array<int, kPads>& defaultPadNotes();

// "A01".."D16".
std::string padLabel(int pad);

// Serialises to exactly kPgmFileSize bytes.
std::vector<std::uint8_t> writeProgram(const Program& program);

// Parses a .PGM. Returns false and fills `error` when the data is not one.
bool readProgram(const std::uint8_t* data, std::size_t size, Program& out,
                 std::string* error = nullptr);

// Clamps every field to the range the MPC accepts. Called before writing, so a
// bad value in a saved project can never produce a file the MPC rejects.
void clampProgram(Program& program);

// -- names -------------------------------------------------------------------

// Makes a name the MPC accepts: ASCII space, letters, digits and
// !#$%&'()-@_{} only, at most 16 characters. Anything else becomes '_', and
// accents are folded to their base letter where that is obvious.
std::string sanitiseName(const std::string& utf8Name, std::size_t maxLength = kMaxNameLength);

// Shortens a name to fit `maxLength` while keeping it readable, instead of
// cutting it off:
//   1. drops filler words (loop, sample, wav, final, copy ...), keeping numbers;
//   2. joins the words CamelCase instead of with spaces or underscores;
//   3. takes the inner vowels out of the longest words (Snare -> Snr);
//   4. shortens the longest words, numbers last;
//   5. cuts what is still left over.
// The result is also sanitised. A name that already fits is only sanitised.
std::string smartName(const std::string& utf8Name, std::size_t maxLength = kMaxNameLength);

// Track names on the MPC's screens: the MPC's own are "Track01" etc.
inline constexpr std::size_t kMaxTrackNameLength = 7;

// Returns `base` shortened with smartName, or with a number squeezed in if it
// collides (case-insensitively, as FAT does) with `taken`. The result is added
// to `taken`.
std::string uniqueName(const std::string& base, std::vector<std::string>& taken,
                       std::size_t maxLength = kMaxNameLength);

} // namespace onethou::mpc
