#include "Sequence.h"
#include "Program.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace onethou::mpc {

namespace {

constexpr std::size_t kBarTableOffset = 0x30;
constexpr std::size_t kTrackTableOffset = 0xFD0;
constexpr std::size_t kTrackStride = 0x30;
constexpr int kTrackEntries = 65;
constexpr std::size_t kMarkerOffset = 0x1C00;
constexpr std::size_t kEventsOffset = 0x1C10;
constexpr std::size_t kEventSize = 16;
constexpr std::uint32_t kEndTick = 0x7FFFFFFF;

void put16(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v & 0xFF);
    b[at + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}
void put32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
void putText(std::vector<std::uint8_t>& b, std::size_t at, const std::string& s, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) b[at + i] = i < s.size() ? static_cast<std::uint8_t>(s[i]) : 0;
}
std::uint32_t get32(const std::uint8_t* b) {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8)
         | (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
}
std::uint32_t get16(const std::uint8_t* b) { return static_cast<std::uint32_t>(b[0] | (b[1] << 8)); }
std::string getText(const std::uint8_t* b, std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n && b[i]; ++i) s.push_back(static_cast<char>(b[i]));
    return s;
}

} // namespace

std::vector<std::uint8_t> writeSequence(const Sequence& in) {
    Sequence seq = in;
    seq.bars = std::clamp(seq.bars, 1, kMaxSequenceBars);
    seq.beatsPerBar = std::clamp(seq.beatsPerBar, 1, 16);
    const int tempo10 = std::clamp(static_cast<int>(std::lround(seq.bpm * 10.0)), 300, 3000);

    // Events past the end of the sequence would never play; drop them.
    std::vector<NoteEvent> events;
    for (const auto& e : seq.events)
        if (e.tick < seq.lengthTicks() && e.track >= 1 && e.track <= 64) events.push_back(e);
    std::stable_sort(events.begin(), events.end(),
                     [](const NoteEvent& a, const NoteEvent& b) { return a.tick < b.tick; });

    // The bar table has to fit between 0x30 and the track table.
    const std::size_t total = kEventsOffset + kEventSize /* tempo record */
                            + events.size() * kEventSize + kEventSize /* end */;
    std::vector<std::uint8_t> b(total, 0);

    put32(b, 0x00, static_cast<std::uint32_t>(total));
    putText(b, 0x04, "MPC1000 SEQ 4.40", 16);

    // Bytes 0x14..0x1B as an MPC-saved looping sequence has them. 0x17 is the
    // loop switch; 0x1A..0x1B (1000) is constant in every file seen.
    b[0x15] = 0x2A;
    b[0x16] = 0x01;
    b[0x17] = seq.loop ? 0x01 : 0x00;
    b[0x18] = 0x01;
    put16(b, 0x1A, 1000);
    put16(b, 0x1C, static_cast<std::uint32_t>(seq.bars));
    put16(b, 0x20, static_cast<std::uint32_t>(tempo10));

    // Bar start ticks, plus one entry for the end. The top byte is 0x60 for a
    // 4/4 bar in every file seen; it is written as the bar's ticks / 4 so other
    // meters are at least self-consistent (384 / 4 = 96 = 0x60).
    const std::uint32_t barTicks = static_cast<std::uint32_t>(seq.ticksPerBar());
    const std::uint32_t meterByte = std::min<std::uint32_t>(barTicks / 4, 0xFF);
    const std::size_t maxTableEntries = (kTrackTableOffset - kBarTableOffset) / 4;
    for (std::size_t i = 0; i <= static_cast<std::size_t>(seq.bars) && i < maxTableEntries; ++i)
        put32(b, kBarTableOffset + i * 4,
              (static_cast<std::uint32_t>(i) * barTicks & 0xFFFFFF) | (meterByte << 24));

    // Tracks 1..64. Entry 0 is unused by the MPC and left zero. Track names
    // are kept to 7 characters, like the MPC's own "Track01", and unique.
    std::vector<std::string> trackNames;
    bool trackUsed[kTrackEntries] = {};
    for (const auto& e : events) trackUsed[e.track] = true;
    for (int t = 1; t < kTrackEntries; ++t) {
        const std::size_t at = kTrackTableOffset + static_cast<std::size_t>(t) * kTrackStride;
        std::string name = seq.trackName[t];
        if (name.empty()) {
            char text[16];
            std::snprintf(text, sizeof(text), "Track%02d", t);
            name = text;
        }
        putText(b, at + 0x00, uniqueName(name, trackNames, kMaxTrackNameLength), 16);
        putText(b, at + 0x11, smartName(seq.trackProgram[t]), 16);
        // +0x22 is what links the track to its program: 0xFF means PGM OFF
        // whatever name is written at +0x11, and 0x01 is what the MPC saves
        // for a track whose PGM is set (seen in a memory save from an
        // MPC1000 on the stock OS). +0x23 is 0x01 on tracks holding events.
        const bool hasProgram = !seq.trackProgram[t].empty();
        b[at + 0x22] = hasProgram ? 0x01 : 0xFF;
        b[at + 0x23] = trackUsed[t] ? 0x01 : 0x00;
        b[at + 0x24] = 0x64;      // velocity ratio 100%
        b[at + 0x28] = 0x1E;
        b[at + 0x2A] = 0x6E;
        b[at + 0x2F] = 0x32;
    }

    // The marker that precedes the events, then the tempo record the MPC
    // always writes at tick 0 (ratio 100.00%).
    std::memset(&b[kMarkerOffset], 0xFF, 16);
    b[kMarkerOffset + 5] = 0x00;

    std::size_t at = kEventsOffset;
    b[at + 5] = 0x81;
    put16(b, at + 8, 10000);
    std::memset(&b[at + 12], 0xFF, 4);
    at += kEventSize;

    for (const auto& e : events) {
        put32(b, at, e.tick);
        b[at + 4] = static_cast<std::uint8_t>(e.track);
        b[at + 5] = 0x90;
        b[at + 6] = static_cast<std::uint8_t>(std::clamp(e.note, 0, 127));
        b[at + 7] = static_cast<std::uint8_t>(std::clamp(e.velocity, 1, 127));
        put16(b, at + 8, static_cast<std::uint32_t>(std::clamp(e.length, 1, 0xFFFF)));
        at += kEventSize;
    }

    put32(b, at, kEndTick);
    std::memset(&b[at + 4], 0xFF, 12);
    return b;
}

bool readSequence(const std::uint8_t* data, std::size_t size, Sequence& out, std::string* error) {
    if (!data || size < kEventsOffset + kEventSize || std::memcmp(data + 4, "MPC1000 SEQ", 11) != 0) {
        if (error) *error = "not an MPC1000 sequence";
        return false;
    }
    Sequence seq;
    seq.bars = static_cast<int>(get16(data + 0x1C));
    seq.bpm = get16(data + 0x20) / 10.0;
    seq.loop = data[0x17] != 0;
    const std::uint32_t bar0 = get32(data + 0x30) & 0xFFFFFF;
    const std::uint32_t bar1 = get32(data + 0x34) & 0xFFFFFF;
    if (bar1 > bar0) seq.beatsPerBar = static_cast<int>((bar1 - bar0) / kTicksPerQuarter);

    for (int t = 1; t < kTrackEntries; ++t) {
        const std::uint8_t* e = data + kTrackTableOffset + static_cast<std::size_t>(t) * kTrackStride;
        seq.trackName[t] = getText(e, 16);
        seq.trackProgram[t] = getText(e + 0x11, 16);
    }

    for (std::size_t at = kEventsOffset; at + kEventSize <= size; at += kEventSize) {
        const std::uint8_t* r = data + at;
        const std::uint32_t tick = get32(r);
        if (tick == kEndTick) break;
        if (r[5] != 0x90) continue;
        NoteEvent e;
        e.tick = tick;
        e.track = r[4];
        e.note = r[6];
        e.velocity = r[7];
        e.length = static_cast<int>(get16(r + 8));
        seq.events.push_back(e);
    }
    out = seq;
    return true;
}

} // namespace onethou::mpc
