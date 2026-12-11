#include "Widgets.h"

#include "../core/FileIo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace onethou::app {

using acm::ui::theme;

Form::Form(Ui& u, Rect a, float label)
    : ui(u), area(a), labelWidth(theme().scaled(label)),
      rowHeight(theme().rowHeight), gap(theme().scaled(4.0f)) {}

Rect Form::row(float height) {
    const Rect r = area.removeFromTop(height > 0.0f ? height : rowHeight);
    area.removeFromTop(gap);
    return r;
}

Rect Form::field(const char* label) {
    Rect r = row();
    const Rect l = r.removeFromLeft(labelWidth);
    ui.labelDim(l, label);
    return r;
}

void Form::header(const char* title) {
    space(4.0f);
    Rect r = row(theme().rowHeight);
    const auto& t = theme();
    ui.label(r, title, t.accent, t.fontUiBold);
    ui.draw().addLine({ r.x, r.bottom() }, { r.right(), r.bottom() }, t.border);
}

void Form::space(float pixels) { area.removeFromTop(theme().scaled(pixels)); }

bool Form::intRow(const char* label, int& value, int lo, int hi, const char* suffix) {
    Rect r = field(label);
    if (suffix) {
        const Rect s = r.removeFromRight(theme().scaled(40.0f));
        ui.labelDim(s, suffix);
    }
    return ui.intField(ui.id(label), r, value, lo, hi);
}

bool Form::sliderRow(const char* label, int& value, int lo, int hi, const char* suffix) {
    Rect r = field(label);
    const auto& t = theme();
    Rect numberRect = r.removeFromRight(t.scaled(52.0f));
    r.removeFromRight(t.scaled(6.0f));
    float norm = hi > lo ? static_cast<float>(value - lo) / static_cast<float>(hi - lo) : 0.0f;
    bool changed = false;
    if (ui.sliderNormalised(ui.id(std::string(label) + "#s"), r.deflated(t.scaled(3.0f)), norm, t.control)) {
        const int v = lo + static_cast<int>(std::lround(norm * static_cast<float>(hi - lo)));
        if (v != value) { value = v; changed = true; }
    }
    if (suffix) {
        const Rect s = numberRect.removeFromRight(t.scaled(16.0f));
        ui.labelDim(s, suffix);
    }
    if (ui.intField(ui.id(std::string(label) + "#n"), numberRect, value, lo, hi)) changed = true;
    return changed;
}

bool Form::floatRow(const char* label, float& value, float lo, float hi, const char* format) {
    double v = value;
    const bool changed = numberField(ui, ui.id(label), field(label), v, lo, hi, format);
    if (changed) value = static_cast<float>(v);
    return changed;
}

bool Form::doubleRow(const char* label, double& value, double lo, double hi, const char* format) {
    return numberField(ui, ui.id(label), field(label), value, lo, hi, format);
}

bool Form::comboRow(const char* label, const std::vector<std::string>& items, int& index) {
    return ui.combo(ui.id(label), field(label), items, index);
}

bool Form::checkRow(const char* label, bool& value) {
    Rect r = row();
    r.removeFromLeft(labelWidth);
    return ui.checkbox(ui.id(label), r, label, value);
}

bool Form::textRow(const char* label, std::string& value, const char* placeholder) {
    return ui.textField(ui.id(label), field(label), value, placeholder, true);
}

bool numberField(Ui& ui, acm::ui::UiId id, const Rect& rect, double& value, double lo, double hi,
                 const char* format) {
    char text[64];
    std::snprintf(text, sizeof(text), format, value);
    std::string s = text;
    if (ui.textField(id, rect, s, {}, true)) {
        char* end = nullptr;
        const double parsed = std::strtod(s.c_str(), &end);
        if (end != s.c_str()) {
            const double clamped = std::clamp(parsed, lo, hi);
            if (clamped != value) {
                value = clamped;
                return true;
            }
        }
    }
    return false;
}

void drawWaveform(DrawList& list, const Rect& rect, const acm::SampleBuffer& buffer,
                  const Colour& colour, std::int64_t viewStart, std::int64_t viewEnd) {
    const auto& ov = buffer.overview();
    if (ov.buckets <= 0 || buffer.frames() <= 0 || rect.width < 2.0f) return;
    if (viewEnd <= viewStart) viewEnd = buffer.frames();

    const float mid = rect.y + rect.height * 0.5f;
    const float half = rect.height * 0.48f;
    const int columns = static_cast<int>(rect.width);
    const double framesPerColumn = static_cast<double>(viewEnd - viewStart) / columns;
    const double bucketsPerFrame = static_cast<double>(ov.buckets) / static_cast<double>(buffer.frames());

    for (int x = 0; x < columns; ++x) {
        const double f0 = static_cast<double>(viewStart) + x * framesPerColumn;
        const double f1 = f0 + framesPerColumn;
        int b0 = static_cast<int>(f0 * bucketsPerFrame);
        int b1 = std::max(b0 + 1, static_cast<int>(f1 * bucketsPerFrame));
        b0 = std::clamp(b0, 0, ov.buckets - 1);
        b1 = std::clamp(b1, b0 + 1, ov.buckets);
        float lo = 0.0f, hi = 0.0f;
        for (int b = b0; b < b1; ++b) {
            lo = std::min(lo, ov.minimum[static_cast<std::size_t>(b)]);
            hi = std::max(hi, ov.maximum[static_cast<std::size_t>(b)]);
        }
        const float px = rect.x + static_cast<float>(x) + 0.5f;
        list.addLine({ px, mid - std::min(hi, 1.0f) * half }, { px, mid - std::max(lo, -1.0f) * half + 1.0f },
                     colour);
    }
}

bool trimEditor(Ui& ui, acm::ui::UiId id, const Rect& rect, const acm::SampleBuffer& buffer,
                std::int64_t& start, std::int64_t& end, std::int64_t playhead) {
    const auto& t = theme();
    DrawList& list = ui.draw();
    list.addRectFilled(rect, t.panelSunken, t.cornerRadius);
    list.addRect(rect, t.border, 1.0f, t.cornerRadius);

    const std::int64_t frames = std::max<std::int64_t>(1, buffer.frames());
    if (end <= 0 || end > frames) end = frames;
    start = std::clamp<std::int64_t>(start, 0, end - 1);

    const Rect wave = rect.deflated(t.scaled(2.0f));
    const auto xFor = [&](std::int64_t f) {
        return wave.x + wave.width * static_cast<float>(static_cast<double>(f) / static_cast<double>(frames));
    };
    const auto frameFor = [&](float x) {
        const double n = std::clamp((x - wave.x) / std::max(1.0f, wave.width), 0.0f, 1.0f);
        return static_cast<std::int64_t>(n * static_cast<double>(frames));
    };

    drawWaveform(list, wave, buffer, t.textFaint);
    // The kept region, brighter.
    const float xs = xFor(start), xe = xFor(end);
    list.pushClip(Rect{ xs, wave.y, std::max(0.0f, xe - xs), wave.height });
    drawWaveform(list, wave, buffer, t.accent);
    list.popClip();
    list.addRectFilled(Rect{ wave.x, wave.y, xs - wave.x, wave.height }, t.background.withAlpha(0.45f));
    list.addRectFilled(Rect{ xe, wave.y, wave.right() - xe, wave.height }, t.background.withAlpha(0.45f));

    // Handles: grab whichever is nearer to the press.
    const float grab = t.scaled(8.0f);
    const acm::ui::UiId startId = id ^ 0x5157, endId = id ^ 0xE4D1;
    const Rect startHandle{ xs - grab, rect.y, grab * 2.0f, rect.height };
    const Rect endHandle{ xe - grab, rect.y, grab * 2.0f, rect.height };

    bool changed = false;
    bool hovered = false, held = false;
    const bool nearStart = std::abs(ui.input().mousePosition.x - xs) <= std::abs(ui.input().mousePosition.x - xe);
    if (nearStart) {
        ui.buttonBehaviour(startId, startHandle, hovered, held);
        if (hovered || held) ui.setCursor(acm::ui::Cursor::ResizeHorizontal);
        hovered = false;
        ui.buttonBehaviour(endId, endHandle, hovered, held);
    } else {
        ui.buttonBehaviour(endId, endHandle, hovered, held);
        if (hovered || held) ui.setCursor(acm::ui::Cursor::ResizeHorizontal);
        hovered = false;
        ui.buttonBehaviour(startId, startHandle, hovered, held);
    }
    if (hovered) ui.setCursor(acm::ui::Cursor::ResizeHorizontal);

    if (ui.isActive(startId)) {
        const auto f = std::clamp<std::int64_t>(frameFor(ui.input().mousePosition.x), 0, end - 64);
        if (f != start) { start = std::max<std::int64_t>(0, f); changed = true; }
        ui.setCursor(acm::ui::Cursor::ResizeHorizontal);
    }
    if (ui.isActive(endId)) {
        const auto f = std::clamp<std::int64_t>(frameFor(ui.input().mousePosition.x), start + 64, frames);
        if (f != end) { end = f; changed = true; }
        ui.setCursor(acm::ui::Cursor::ResizeHorizontal);
    }

    list.addLine({ xs, rect.y }, { xs, rect.bottom() }, t.control, 2.0f);
    list.addLine({ xe, rect.y }, { xe, rect.bottom() }, t.control, 2.0f);
    list.addTriangleFilled({ xs, rect.y }, { xs + grab, rect.y }, { xs, rect.y + grab }, t.control);
    list.addTriangleFilled({ xe, rect.y }, { xe - grab, rect.y }, { xe, rect.y + grab }, t.control);

    if (playhead >= 0) {
        const float px = xFor(playhead);
        list.addLine({ px, rect.y }, { px, rect.bottom() }, t.text.withAlpha(0.8f), 1.0f);
    }
    return changed;
}

std::string formatSeconds(double seconds) {
    char text[32];
    if (seconds < 60.0)
        std::snprintf(text, sizeof(text), "%.3f s", seconds);
    else
        std::snprintf(text, sizeof(text), "%d:%06.3f", static_cast<int>(seconds / 60.0), std::fmod(seconds, 60.0));
    return text;
}

std::string formatBytes(std::uint64_t bytes) {
    char text[32];
    if (bytes < 1024) std::snprintf(text, sizeof(text), "%llu B", static_cast<unsigned long long>(bytes));
    else if (bytes < 1024 * 1024) std::snprintf(text, sizeof(text), "%.0f KB", bytes / 1024.0);
    else std::snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
    return text;
}

void drawDragGhost(Ui& ui) {
    if (!ui.dragging()) return;
    const auto& t = theme();
    const std::string name = acm::pathLeaf(ui.dragPayload());
    const Vec2 p = ui.input().mousePosition;
    const auto& f = ui.font(t.fontUi);
    const float w = std::min(t.scaled(260.0f), f.textWidth(name) + t.scaled(16.0f));
    const Rect r{ p.x + t.scaled(12.0f), p.y + t.scaled(8.0f), w, t.rowHeight };
    ui.overlay().addRectFilled(r, t.panelRaised, t.cornerRadius);
    ui.overlay().addRect(r, t.accent, 1.0f, t.cornerRadius);
    ui.overlay().addTextClipped(f, r.deflated(t.scaled(6.0f)), t.text, name);
}

void dimText(Ui& ui, const Rect& rect, const std::string& text) {
    ui.labelDim(rect, text);
}

} // namespace onethou::app
