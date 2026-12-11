// Form helpers shared by the views: labelled rows of controls, a waveform
// with trim handles, and pad tiles.
#pragma once

#include "../audio/SampleBuffer.h"
#include "../ui/Ui.h"

#include <cstdint>
#include <string>
#include <vector>

namespace onethou::app {

using acm::ui::Ui;
using acm::gfx::Rect;
using acm::gfx::Vec2;
using acm::gfx::Colour;
using acm::gfx::DrawList;

// Lays out label/control rows top to bottom inside a rectangle.
struct Form {
    Ui& ui;
    Rect area;
    float labelWidth;
    float rowHeight;
    float gap;

    Form(Ui& ui, Rect area, float labelWidth = 110.0f);

    Rect row(float height = 0.0f);              // the whole next row
    Rect field(const char* label);              // label drawn, returns the control part
    void header(const char* title);
    void space(float pixels = 6.0f);

    bool intRow(const char* label, int& value, int lo, int hi, const char* suffix = nullptr);
    bool floatRow(const char* label, float& value, float lo, float hi, const char* format = "%.1f");
    bool doubleRow(const char* label, double& value, double lo, double hi, const char* format = "%.1f");
    bool comboRow(const char* label, const std::vector<std::string>& items, int& index);
    bool checkRow(const char* label, bool& value);
    bool textRow(const char* label, std::string& value, const char* placeholder = "");
    bool sliderRow(const char* label, int& value, int lo, int hi, const char* suffix = nullptr);
};

// A typed-in number. Returns true when a new value was committed.
bool numberField(Ui& ui, acm::ui::UiId id, const Rect& rect, double& value, double lo, double hi,
                 const char* format);

// Min/max waveform from a buffer's overview, over [viewStart, viewEnd) frames.
void drawWaveform(DrawList& list, const Rect& rect, const acm::SampleBuffer& buffer,
                  const Colour& colour, std::int64_t viewStart = 0, std::int64_t viewEnd = 0);

// Waveform with draggable start/end trim handles. Returns true while the trim
// changed this frame. `end` == 0 means the end of the file.
bool trimEditor(Ui& ui, acm::ui::UiId id, const Rect& rect, const acm::SampleBuffer& buffer,
                std::int64_t& start, std::int64_t& end, std::int64_t playhead = -1);

// Converts a frame count to "1.234 s".
std::string formatSeconds(double seconds);
std::string formatBytes(std::uint64_t bytes);

// The ghost that follows the pointer during an internal drag.
void drawDragGhost(Ui& ui);

// Small label in the dim colour, left aligned.
void dimText(Ui& ui, const Rect& rect, const std::string& text);

} // namespace onethou::app
