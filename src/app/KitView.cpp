#include "KitView.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"
#include "../platform/FileDialog.h"
#include "../project/Randomizer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace onethou::app {

using acm::ui::theme;
using acm::ui::MouseButton;
namespace mpc = onethou::mpc;

namespace {

const std::vector<std::string>& filterNames1() {
    static const std::vector<std::string> v = { "Off", "Lowpass", "Bandpass", "Highpass" };
    return v;
}
const std::vector<std::string>& filterNames2() {
    static const std::vector<std::string> v = { "Off", "Lowpass", "Bandpass", "Highpass", "Link" };
    return v;
}
const std::vector<std::string>& sliderParams() {
    static const std::vector<std::string> v = { "Tune", "Filter", "Layer", "Attack", "Decay" };
    return v;
}
std::vector<std::string> padNames() {
    std::vector<std::string> v;
    for (int p = 0; p < mpc::kPads; ++p) v.push_back(mpc::padLabel(p));
    return v;
}
std::vector<std::string> muteGroupNames() {
    std::vector<std::string> v{ "Off" };
    for (int g = 1; g <= 32; ++g) v.push_back(std::to_string(g));
    return v;
}

template <typename E>
bool enumCombo(Form& form, const char* label, const std::vector<std::string>& names, E& value) {
    int i = static_cast<int>(value);
    if (form.comboRow(label, names, i)) {
        value = static_cast<E>(i);
        return true;
    }
    return false;
}

} // namespace

void Context::notify(const std::string& text, bool error) {
    if (ui) ui->notify(text, error ? theme().danger : theme().accent, error ? 6.0f : 3.0f);
}

// -- actions --------------------------------------------------------------------

void KitView::useFile(const std::string& path) {
    auto& kit = ctx_->kit;
    // A double-click replaces the selected layer: that is what "use this" means
    // when auditioning alternatives for a slot.
    kit.assign(pad_, path, layer_);
    modified();
    playPad(pad_);
}

void KitView::assignFolder(int startPad, const std::string& folder) {
    const auto files = project::collectAudioFiles(folder, false);
    int pad = startPad;
    for (const auto& f : files) {
        if (pad >= mpc::kPads) break;
        ctx_->kit.clearPad(pad);
        ctx_->kit.assign(pad, f, 0);
        ++pad;
    }
    if (!files.empty()) {
        modified();
        ctx_->notify("filled " + std::to_string(pad - startPad) + " pads from " + acm::pathLeaf(folder));
    } else {
        ctx_->notify("no audio files directly in that folder", true);
    }
}

float KitView::normaliseGain(const project::LayerSource& src, const acm::SampleBuffer& buffer) {
    float gain = std::pow(10.0f, src.render.gainDb / 20.0f);
    if (!src.render.normalise) return gain;
    const std::string key = project::renderKey(src.path, src.render);
    float peak = 0.0f;
    if (auto it = peakCache_.find(key); it != peakCache_.end()) {
        peak = it->second;
    } else {
        const std::int64_t s = std::clamp<std::int64_t>(src.render.trimStart, 0, buffer.frames());
        const std::int64_t e = src.render.trimEnd > 0 ? std::min(src.render.trimEnd, buffer.frames()) : buffer.frames();
        for (int c = 0; c < buffer.channels(); ++c)
            for (std::int64_t i = s; i < e; ++i) peak = std::max(peak, std::abs(buffer.channel(c)[i]));
        peakCache_[key] = peak;
    }
    if (peak > 1e-6f) gain *= std::pow(10.0f, src.render.normaliseDb / 20.0f) / peak;
    return gain;
}

void KitView::playPad(int pad, int velocity) {
    if (pad < 0 || pad >= mpc::kPads) return;
    const auto& kit = ctx_->kit;
    const auto& p = kit.program.pads[static_cast<std::size_t>(pad)];
    flash_[pad] = 1.0f;

    // Mute group: every other pad in the group is choked.
    std::vector<int> choke;
    if (p.muteGroup > 0)
        for (int q = 0; q < mpc::kPads; ++q)
            if (q != pad && kit.program.pads[static_cast<std::size_t>(q)].muteGroup == p.muteGroup) choke.push_back(q);

    bool waiting = false;
    bool first = true;
    for (int l = 0; l < mpc::kLayers; ++l) {
        const auto& src = kit.sources[static_cast<std::size_t>(pad)][static_cast<std::size_t>(l)];
        const auto& layer = p.layers[static_cast<std::size_t>(l)];
        if (src.empty()) continue;
        if (velocity < layer.rangeLower || velocity > layer.rangeUpper) continue;
        auto buffer = ctx_->cache->request(src.path);
        if (!buffer) {
            waiting = true;
            continue;
        }
        PlayOptions o;
        o.tag = pad;
        o.exclusive = first && p.voiceOverlap == mpc::VoiceOverlap::Mono;
        o.choke = first ? choke : std::vector<int>{};
        first = false;
        const float velocityGain = 1.0f - (p.velocityToLevel / 100.0f) * (1.0f - velocity / 127.0f);
        o.gain = normaliseGain(src, *buffer) * (layer.level / 100.0f) * (p.mixerLevel / 100.0f) * velocityGain;
        o.pan = (p.mixerPan - 50) / 50.0f;
        o.cents = layer.tuning;
        o.start = src.render.trimStart;
        o.end = src.render.trimEnd;
        o.reverse = src.render.reverse;
        o.fadeInMs = src.render.fadeInMs;
        o.fadeOutMs = src.render.fadeOutMs;
        ctx_->player->play(buffer, o);
    }
    pendingPad_ = waiting ? pad : -1;
}

void KitView::onDecoded(const std::string& path) {
    if (pendingPad_ < 0) return;
    for (const auto& src : ctx_->kit.sources[static_cast<std::size_t>(pendingPad_)])
        if (src.path == path) {
            const int pad = pendingPad_;
            pendingPad_ = -1;
            playPad(pad);
            return;
        }
}

void KitView::newKit() {
    if (ctx_->kitModified && !acm::platform::confirmDialog(ctx_->window, "New kit", "Discard the changes to this kit?"))
        return;
    ctx_->kit.clearAll();
    ctx_->kitPath.clear();
    ctx_->kitModified = false;
    pad_ = 0;
    layer_ = 0;
}

void KitView::openKit() {
    if (ctx_->kitModified && !acm::platform::confirmDialog(ctx_->window, "Open kit", "Discard the changes to this kit?"))
        return;
    const std::string path = acm::platform::openFileDialog(
        ctx_->window, "Open a kit or an MPC program",
        { { "Kits and MPC programs", "*.1kit;*.pgm" }, { "onethou kit", "*.1kit" }, { "MPC1000 program", "*.pgm" } },
        ctx_->lastKitFolder);
    if (path.empty()) return;
    ctx_->lastKitFolder = acm::pathParent(path);

    std::string error;
    project::Kit kit;
    kit.defaultRender = ctx_->kit.defaultRender;
    const bool isPgm = acm::pathExtension(path) == ".pgm";
    const bool ok = isPgm ? project::importPgm(path, kit, &error) : project::loadKit(path, kit, &error);
    if (!ok) {
        acm::platform::messageDialog(ctx_->window, "Could not open", error, true);
        return;
    }
    ctx_->kit = std::move(kit);
    ctx_->kitPath = isPgm ? std::string{} : path;
    ctx_->kitModified = isPgm;
    pad_ = 0;
    layer_ = 0;
    ctx_->notify(isPgm ? "imported " + acm::pathLeaf(path) : "opened " + acm::pathLeaf(path));
}

bool KitView::saveKit(bool saveAs) {
    std::string path = ctx_->kitPath;
    if (path.empty() || saveAs) {
        path = acm::platform::saveFileDialog(ctx_->window, "Save kit", { { "onethou kit", "*.1kit" } },
                                             ctx_->lastKitFolder, ctx_->kit.name + ".1kit", "1kit");
        if (path.empty()) return false;
    }
    std::string error;
    if (!project::saveKit(path, ctx_->kit, &error)) {
        acm::platform::messageDialog(ctx_->window, "Could not save", error, true);
        return false;
    }
    ctx_->kitPath = path;
    ctx_->lastKitFolder = acm::pathParent(path);
    ctx_->kitModified = false;
    ctx_->notify("saved " + acm::pathLeaf(path));
    return true;
}

void KitView::exportKit() {
    if (ctx_->job->busy()) return;
    if (ctx_->kit.usedPads() == 0) {
        ctx_->notify("put some sounds on pads first", true);
        return;
    }
    const std::string parent = acm::platform::pickFolderDialog(
        ctx_->window, "Export to which folder? (a folder named after the kit is made inside it)",
        ctx_->lastExportFolder);
    if (parent.empty()) return;
    ctx_->lastExportFolder = parent;

    const project::Kit kit = ctx_->kit;
    std::string name = mpc::sanitiseName(kit.name);
    if (name.empty()) name = "KIT";
    const std::string folder = acm::pathJoin(parent, name);
    auto report = std::make_shared<project::ExportReport>();
    Context* ctx = ctx_;
    ctx_->onJobDone = [ctx, report, name] { ctx->showReport(*report, "Kit \"" + name + "\""); };
    ctx_->job->start("Exporting " + name, [kit, folder, report](const auto& progress) {
        *report = project::exportKit(kit, folder, progress);
        return std::string{};
    });
}

// -- drawing -----------------------------------------------------------------

void KitView::render(const Rect& bounds) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    ui.pushId("kit");

    Rect area = bounds.deflated(t.padding);
    drawToolbar(area.removeFromTop(t.rowHeight + t.scaled(6.0f)));
    area.removeFromTop(t.padding);

    const float padsWidth = std::min(area.width * 0.48f, t.scaled(470.0f));
    drawPads(area.removeFromLeft(padsWidth));
    area.removeFromLeft(t.padding * 1.5f);
    drawEditor(area);

    for (float& f : flash_) f = std::max(0.0f, f - ui.deltaSeconds() * 3.0f);
    ui.popId();
}

void KitView::drawToolbar(Rect area) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();

    ui.label(area.removeFromLeft(t.scaled(70.0f)), "KIT NAME", t.textDim, t.fontSmall);
    Rect nameRect = area.removeFromLeft(t.scaled(170.0f));
    std::string name = ctx_->kit.name;
    if (ui.textField(ui.id("name"), nameRect, name, "kit name", true)) {
        const std::string clean = mpc::sanitiseName(name);
        if (clean != ctx_->kit.name) {
            ctx_->kit.name = clean;
            modified();
        }
    }
    area.removeFromLeft(t.padding);

    const float w = t.scaled(64.0f);
    const auto button = [&](const char* label, Ui::ButtonStyle style = Ui::ButtonStyle::Normal) {
        Rect r = area.removeFromLeft(w);
        area.removeFromLeft(t.smallPadding);
        return ui.button(ui.id(label), r, label, style);
    };
    if (button("New")) newKit();
    if (button("Open...")) openKit();
    if (button("Save")) saveKit(false);
    if (button("Save as...")) saveKit(true);

    Rect exportRect = area.removeFromRight(t.scaled(150.0f));
    if (ui.button(ui.id("export"), exportRect, "Export to MPC...", Ui::ButtonStyle::Primary, false,
                  !ctx_->job->busy()))
        exportKit();

    area.removeFromRight(t.padding);
    char info[96];
    std::snprintf(info, sizeof(info), "%d / 64 pads%s", ctx_->kit.usedPads(), ctx_->kitModified ? "   (unsaved)" : "");
    ui.label(area, info, t.textFaint, t.fontSmall, DrawList::Align::Right);
}

void KitView::drawPads(Rect area) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    auto& kit = ctx_->kit;

    // Bank buttons.
    Rect banks = area.removeFromTop(t.rowHeight + t.scaled(4.0f));
    const float bw = (banks.width - t.smallPadding * 3) / 4.0f;
    for (int b = 0; b < 4; ++b) {
        Rect r = banks.removeFromLeft(bw);
        banks.removeFromLeft(t.smallPadding);
        int used = 0;
        for (int p = b * 16; p < b * 16 + 16; ++p)
            if (kit.program.pads[static_cast<std::size_t>(p)].hasSamples() || !kit.sources[static_cast<std::size_t>(p)][0].empty()) ++used;
        char label[32];
        std::snprintf(label, sizeof(label), "BANK %c  %d", 'A' + b, used);
        if (ui.button(ui.id(label), r, label, Ui::ButtonStyle::Toggle, bank_ == b)) bank_ = b;
    }
    area.removeFromTop(t.padding);

    // The grid, laid out as on the MPC: pad 1 bottom-left, 16 top-right.
    const float side = std::min(area.width, area.height - t.scaled(60.0f));
    Rect grid{ area.x, area.y, side, side };
    const float gap = t.scaled(6.0f);
    const float cell = (side - gap * 3) / 4.0f;

    for (int i = 0; i < 16; ++i) {
        const int pad = bank_ * 16 + i;
        const int col = i % 4;
        const int rowFromBottom = i / 4;
        const Rect r{ grid.x + col * (cell + gap), grid.y + (3 - rowFromBottom) * (cell + gap), cell, cell };
        const auto& p = kit.program.pads[static_cast<std::size_t>(pad)];
        const auto& src = kit.sources[static_cast<std::size_t>(pad)];

        const acm::ui::UiId id = ui.id("pad") + static_cast<acm::ui::UiId>(pad) * 7919u;
        bool hovered = false, held = false;
        const bool wasActive = ui.isActive(id);
        ui.buttonBehaviour(id, r, hovered, held);
        if (held && !wasActive) {
            pad_ = pad;
            playPad(pad);
        }
        // "Note on" layers stop when the pad is let go, as on the MPC.
        if (wasActive && !held) {
            bool noteOn = false;
            for (const auto& l : p.layers) noteOn |= l.playMode == mpc::PlayMode::NoteOn && !l.empty();
            if (noteOn) ctx_->player->stop(pad);
        }
        if (hovered && ui.input().mousePressed[static_cast<int>(MouseButton::Right)]) {
            kit.clearPad(pad);
            modified();
        }

        int layers = 0;
        std::string firstName;
        for (int l = 0; l < mpc::kLayers; ++l)
            if (!src[static_cast<std::size_t>(l)].empty()) {
                ++layers;
                if (firstName.empty()) firstName = acm::pathStem(src[static_cast<std::size_t>(l)].path);
            }

        const bool selected = pad == pad_;
        Colour fill = layers ? t.panelRaised : t.panelSunken;
        fill = acm::gfx::lerp(fill, t.accent, flash_[pad] * 0.45f);
        d.addRectFilled(r, fill, t.cornerRadiusLarge);
        if (selected) d.addGlow(r, t.accent.withAlpha(0.5f), t.scaled(6.0f), t.cornerRadiusLarge);
        d.addRect(r, selected ? t.accent : (hovered ? t.borderStrong : t.border), selected ? 2.0f : 1.0f,
                  t.cornerRadiusLarge);

        Rect inner = r.deflated(t.scaled(6.0f));
        Rect top = inner.removeFromTop(t.smallRowHeight);
        ui.label(top, mpc::padLabel(pad), selected ? t.accent : t.textDim, t.fontUiBold);
        if (p.muteGroup > 0) {
            char mg[8];
            std::snprintf(mg, sizeof(mg), "M%d", p.muteGroup);
            ui.label(top, mg, t.control, t.fontSmall, DrawList::Align::Right);
        }
        if (layers) {
            d.addTextClipped(ui.font(t.fontSmall), inner.removeFromTop(t.smallRowHeight), t.text, firstName);
            if (layers > 1) {
                char more[16];
                std::snprintf(more, sizeof(more), "+%d layer%s", layers - 1, layers > 2 ? "s" : "");
                d.addTextClipped(ui.font(t.fontSmall), inner.removeFromTop(t.smallRowHeight), t.textFaint, more);
            }
        } else {
            d.addTextClipped(ui.font(t.fontSmall), inner.removeFromTop(t.smallRowHeight), t.textFaint, "drop a sound");
        }

        // Drops: a file onto a layer (first empty), a folder fills pads from here.
        if (ui.acceptDrop(r, "file")) {
            kit.assign(pad, ui.dragPayload(), -1);
            pad_ = pad;
            modified();
            playPad(pad);
        }
        if (ui.acceptDrop(r, "folder")) assignFolder(pad, ui.dragPayload());
        if (!ui.input().droppedFiles.empty() && r.contains(ui.input().dropPosition)) {
            for (const auto& f : ui.input().droppedFiles) {
                if (acm::directoryExists(f)) assignFolder(pad, f);
                else if (audio::isAudioFile(f)) kit.assign(pad, f, -1);
            }
            pad_ = pad;
            modified();
        }
        if (ui.dragging() && r.contains(ui.input().mousePosition))
            d.addRect(r.deflated(2.0f), t.control, 2.0f, t.cornerRadiusLarge);
    }

    Rect help{ grid.x, grid.bottom() + t.padding, grid.width, t.scaled(50.0f) };
    ui.label(help.removeFromTop(t.smallRowHeight),
             "Click: select + play.  Right-click: clear.  Drag files or folders from the browser.",
             t.textFaint, t.fontSmall);
    ui.label(help.removeFromTop(t.smallRowHeight),
             "Double-click a file in the browser to replace the selected layer.", t.textFaint, t.fontSmall);
}

void KitView::drawEditor(Rect area) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    d.addRectFilled(area, t.panel, t.cornerRadiusLarge);
    d.addRect(area, t.border, 1.0f, t.cornerRadiusLarge);
    area = area.deflated(t.padding);

    // Title.
    Rect title = area.removeFromTop(t.rowHeight);
    char text[64];
    std::snprintf(text, sizeof(text), "PAD %s   note %d", mpc::padLabel(pad_).c_str(),
                  ctx_->kit.program.padNote[static_cast<std::size_t>(pad_)]);
    ui.label(title, text, t.text, t.fontTitle);
    {
        Rect clear = title.removeFromRight(t.scaled(80.0f));
        if (ui.button(ui.id("clearpad"), clear, "Clear pad", Ui::ButtonStyle::Danger)) {
            ctx_->kit.clearPad(pad_);
            modified();
        }
        title.removeFromRight(t.smallPadding);
        Rect play = title.removeFromRight(t.scaled(60.0f));
        if (ui.button(ui.id("playpad"), play, "Play")) playPad(pad_);
        title.removeFromRight(t.smallPadding);
        Rect live = title.removeFromRight(t.scaled(100.0f));
        bool hasAudio = false;
        for (const auto& s : ctx_->kit.sources[static_cast<std::size_t>(pad_)]) hasAudio |= !s.empty();
        if (ui.button(ui.id("tolive"), live, "Send to live", Ui::ButtonStyle::Normal, false, hasAudio)
            && ctx_->sendPadToLive)
            ctx_->sendPadToLive(pad_);
    }
    area.removeFromTop(t.smallPadding);

    // Layer tabs.
    Rect tabs = area.removeFromTop(t.rowHeight);
    const float tw = (tabs.width - t.smallPadding * 3) / 4.0f;
    for (int l = 0; l < mpc::kLayers; ++l) {
        Rect r = tabs.removeFromLeft(tw);
        tabs.removeFromLeft(t.smallPadding);
        const auto& src = ctx_->kit.sources[static_cast<std::size_t>(pad_)][static_cast<std::size_t>(l)];
        std::string label = "Layer " + std::to_string(l + 1) + (src.empty() ? "" : ": " + acm::pathStem(src.path));
        if (ui.button(ui.idFrom(&src, l), r, label, Ui::ButtonStyle::Toggle, layer_ == l)) layer_ = l;
        if (ui.acceptDrop(r, "file")) {
            ctx_->kit.assign(pad_, ui.dragPayload(), l);
            layer_ = l;
            modified();
            playPad(pad_);
        }
    }
    area.removeFromTop(t.padding);

    // Everything else scrolls.
    const float contentHeight = t.scaled(1500.0f);
    Rect content = ui.beginScroll(ui.id("editor"), area, contentHeight);
    content.width -= t.smallPadding;

    // Two columns when there is room.
    const bool twoColumns = content.width > t.scaled(620.0f);
    Rect left = content, right = content;
    if (twoColumns) {
        left = content.withWidth(content.width * 0.5f - t.padding);
        right = Rect{ content.x + content.width * 0.5f + t.padding, content.y, content.width * 0.5f - t.padding, content.height };
    }

    Form formL(ui, left, 120.0f);
    drawLayer(formL, pad_, layer_);
    if (!twoColumns) {
        drawPadSettings(formL, pad_);
        drawProgramSettings(formL);
    } else {
        Form formR(ui, right, 120.0f);
        drawPadSettings(formR, pad_);
        formL.space(10.0f);
        drawProgramSettings(formL);
    }
    ui.endScroll();
}

void KitView::drawLayer(Form& form, int pad, int layer) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    auto& kit = ctx_->kit;
    auto& src = kit.sources[static_cast<std::size_t>(pad)][static_cast<std::size_t>(layer)];
    auto& l = kit.program.pads[static_cast<std::size_t>(pad)].layers[static_cast<std::size_t>(layer)];
    ui.pushId(static_cast<std::uint64_t>(pad * 4 + layer + 1));

    form.header("SAMPLE");
    if (src.empty()) {
        Rect r = form.row(t.scaled(60.0f));
        ui.draw().addRectFilled(r, t.panelSunken, t.cornerRadius);
        ui.draw().addTextClipped(ui.font(t.fontUi), r, t.textFaint,
                                 "Drop a file here, or click a file in the browser and press Use selected",
                                 DrawList::Align::Centre);
        if (ui.acceptDrop(r, "file")) {
            kit.assign(pad, ui.dragPayload(), layer);
            modified();
            playPad(pad);
        }
        Rect buttons = form.row();
        if (ui.button(ui.id("usesel"), buttons.removeFromLeft(t.scaled(120.0f)), "Use selected")) {
            if (onUseSelected) onUseSelected();
        }
        ui.popId();
        return;
    }

    {
        Rect r = form.row();
        ui.draw().addTextClipped(ui.font(t.fontSmall), r, t.textDim, src.path);
    }

    auto buffer = ctx_->cache->get(src.path);
    std::string error;
    Rect waveRect = form.row(t.scaled(96.0f));
    if (buffer) {
        const std::int64_t before0 = src.render.trimStart, before1 = src.render.trimEnd;
        std::int64_t end = src.render.trimEnd > 0 ? src.render.trimEnd : buffer->frames();
        const std::int64_t playhead = ctx_->player->position(pad);
        if (trimEditor(ui, ui.id("trim"), waveRect, *buffer, src.render.trimStart, end, playhead)) {
            src.render.trimEnd = end >= buffer->frames() ? 0 : end;
        }
        if (src.render.trimStart != before0 || src.render.trimEnd != before1) modified();

        Rect info = form.row(t.smallRowHeight);
        const double rate = buffer->sampleRate();
        const std::int64_t e = src.render.trimEnd > 0 ? src.render.trimEnd : buffer->frames();
        char text[160];
        std::snprintf(text, sizeof(text), "%s  %d ch  %.1f kHz   start %s   length %s",
                      formatSeconds(buffer->durationSeconds()).c_str(), buffer->channels(), rate / 1000.0,
                      formatSeconds(src.render.trimStart / rate).c_str(),
                      formatSeconds((e - src.render.trimStart) / rate).c_str());
        ui.label(info, text, t.textFaint, t.fontSmall);
    } else if (ctx_->cache->failed(src.path, &error)) {
        ui.draw().addRectFilled(waveRect, t.panelSunken, t.cornerRadius);
        ui.draw().addTextClipped(ui.font(t.fontUi), waveRect, t.danger, "cannot read: " + error, DrawList::Align::Centre);
    } else {
        ui.draw().addRectFilled(waveRect, t.panelSunken, t.cornerRadius);
        ui.draw().addTextClipped(ui.font(t.fontUi), waveRect, t.textFaint, "loading...", DrawList::Align::Centre);
    }

    {
        Rect r = form.row();
        const float w = t.scaled(84.0f);
        if (ui.button(ui.id("play"), r.removeFromLeft(w), "Play")) playPad(pad);
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("resettrim"), r.removeFromLeft(w), "Reset trim")) {
            src.render.trimStart = 0;
            src.render.trimEnd = 0;
            modified();
        }
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("replace"), r.removeFromLeft(w), "Use selected")) {
            if (onUseSelected) onUseSelected();
        }
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("remove"), r.removeFromLeft(w), "Remove", Ui::ButtonStyle::Danger)) {
            src = {};
            l = {};
            modified();
            ui.popId();
            return;
        }
    }

    std::string mpcName = src.mpcName;
    if (form.textRow("Name on MPC", mpcName, "16 characters")) {
        src.mpcName = mpc::sanitiseName(mpcName);
        l.name = src.mpcName;
        modified();
    }

    form.header("RENDER");
    bool changed = false;
    changed |= form.checkRow("Normalise", src.render.normalise);
    if (src.render.normalise) changed |= form.floatRow("Peak (dB)", src.render.normaliseDb, -24.0f, 0.0f, "%.1f");
    changed |= form.floatRow("Gain (dB)", src.render.gainDb, -48.0f, 24.0f, "%.1f");
    changed |= form.floatRow("Fade in (ms)", src.render.fadeInMs, 0.0f, 10000.0f, "%.1f");
    changed |= form.floatRow("Fade out (ms)", src.render.fadeOutMs, 0.0f, 10000.0f, "%.1f");
    bool trimSilence = src.render.trimSilenceDb > -120.0f;
    if (form.checkRow("Trim leading silence", trimSilence)) {
        src.render.trimSilenceDb = trimSilence ? -50.0f : -120.0f;
        changed = true;
    }
    changed |= form.checkRow("Reverse", src.render.reverse);
    changed |= form.checkRow("Make mono (saves MPC memory)", src.render.forceMono);
    {
        Rect r = form.row();
        r.removeFromLeft(form.labelWidth);
        if (ui.button(ui.id("asdefault"), r.removeFromLeft(t.scaled(190.0f)), "Use as default for new sounds",
                      Ui::ButtonStyle::Ghost)) {
            auto def = src.render;
            def.trimStart = 0;
            def.trimEnd = 0;
            kit.defaultRender = def;
            ctx_->notify("new sounds will use these render settings");
        }
    }
    if (changed) modified();

    form.header("MPC LAYER");
    bool layerChanged = false;
    layerChanged |= form.sliderRow("Level", l.level, 0, 100);
    int semis = l.tuning / 100;
    int cents = l.tuning % 100;
    if (form.intRow("Tune (semitones)", semis, -36, 36)) { l.tuning = std::clamp(semis * 100 + cents, -3600, 3600); layerChanged = true; }
    if (form.intRow("Tune (cents)", cents, -99, 99)) { l.tuning = std::clamp(semis * 100 + cents, -3600, 3600); layerChanged = true; }
    layerChanged |= form.intRow("Velocity low", l.rangeLower, 0, 127);
    layerChanged |= form.intRow("Velocity high", l.rangeUpper, 0, 127);
    if (l.rangeUpper < l.rangeLower) l.rangeUpper = l.rangeLower;
    layerChanged |= enumCombo(form, "Play mode", { "One shot", "Note on" }, l.playMode);
    if (layerChanged) modified();
    ui.popId();
}

void KitView::drawPadSettings(Form& form, int pad) {
    auto& p = ctx_->kit.program.pads[static_cast<std::size_t>(pad)];
    Ui& ui = *ctx_->ui;
    ui.pushId(static_cast<std::uint64_t>(9000 + pad));
    bool c = false;

    form.header("PAD");
    c |= enumCombo(form, "Voice overlap", { "Poly", "Mono" }, p.voiceOverlap);
    {
        int mg = p.muteGroup;
        if (form.comboRow("Mute group", muteGroupNames(), mg)) { p.muteGroup = mg; c = true; }
    }
    int note = ctx_->kit.program.padNote[static_cast<std::size_t>(pad)];
    {
        // Note 0 = C-1 here; the Rytm and others may label octaves one lower.
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        char text[48];
        std::snprintf(text, sizeof(text), "%s%d%s", names[note % 12], note / 12 - 1,
                      note < 35 || note > 98 ? "  (outside MPC's own 35-98 range)" : "");
        Rect r = form.field("Note name");
        ui.label(r, text, note < 35 || note > 98 ? theme().control : theme().textDim, theme().fontSmall);
    }
    if (form.intRow("MIDI note", note, 0, 127)) {
        ctx_->kit.program.padNote[static_cast<std::size_t>(pad)] = note;
        c = true;
    }

    form.header("ENVELOPE");
    c |= form.sliderRow("Attack", p.attack, 0, 100);
    c |= form.sliderRow("Decay", p.decay, 0, 100);
    c |= enumCombo(form, "Decay mode", { "End", "Start" }, p.decayMode);
    c |= form.sliderRow("Velocity > level", p.velocityToLevel, 0, 100);

    form.header("FILTER 1");
    {
        int ft = static_cast<int>(p.filter1.type);
        if (form.comboRow("Type", filterNames1(), ft)) { p.filter1.type = static_cast<mpc::FilterType>(ft); c = true; }
    }
    ui.pushId("f1");
    c |= form.sliderRow("Frequency", p.filter1.frequency, 0, 100);
    c |= form.sliderRow("Resonance", p.filter1.resonance, 0, 100);
    c |= form.sliderRow("Velocity > freq", p.filter1.velocityToFrequency, 0, 100);
    ui.popId();

    form.header("FILTER 2");
    ui.pushId("f2");
    {
        int ft = static_cast<int>(p.filter2.type);
        if (form.comboRow("Type", filterNames2(), ft)) { p.filter2.type = static_cast<mpc::FilterType>(ft); c = true; }
    }
    c |= form.sliderRow("Frequency", p.filter2.frequency, 0, 100);
    c |= form.sliderRow("Resonance", p.filter2.resonance, 0, 100);
    c |= form.sliderRow("Velocity > freq", p.filter2.velocityToFrequency, 0, 100);
    ui.popId();
    c |= enumCombo(form, "Attenuation", { "0 dB", "-6 dB", "-12 dB" }, p.filterAttenuation);

    form.header("MIXER");
    c |= form.sliderRow("Level", p.mixerLevel, 0, 100);
    c |= form.sliderRow("Pan (50 = C)", p.mixerPan, 0, 100);
    c |= enumCombo(form, "Output", { "Stereo", "1-2", "3-4" }, p.output);
    c |= enumCombo(form, "FX send", { "Off", "FX 1", "FX 2" }, p.fxSend);
    c |= form.sliderRow("FX send level", p.fxSendLevel, 0, 100);

    {
        Rect r = form.row();
        r.removeFromLeft(form.labelWidth);
        if (ui.button(ui.id("copyall"), r.removeFromLeft(theme().scaled(210.0f)), "Copy these settings to bank",
                      Ui::ButtonStyle::Ghost)) {
            const int bank = pad / 16;
            for (int q = bank * 16; q < bank * 16 + 16; ++q) {
                if (q == pad) continue;
                auto& target = ctx_->kit.program.pads[static_cast<std::size_t>(q)];
                const auto layers = target.layers;
                const int mg = target.muteGroup;
                target = p;
                target.layers = layers;
                target.muteGroup = mg;
            }
            c = true;
            ctx_->notify("pad settings copied to the other 15 pads of the bank (layers and mute groups kept)");
        }
    }
    if (c) modified();
    ui.popId();
}

void KitView::drawProgramSettings(Form& form) {
    auto& prog = ctx_->kit.program;
    Ui& ui = *ctx_->ui;
    bool c = false;
    form.header("PROGRAM");
    c |= form.intRow("Program change", prog.midiProgramChange, 0, 128, "0=off");
    {
        Rect r = form.row();
        r.removeFromLeft(form.labelWidth);
        if (ui.button(ui.id("resetnotes"), r.removeFromLeft(theme().scaled(190.0f)), "Reset pad notes to default",
                      Ui::ButtonStyle::Ghost)) {
            prog.padNote = mpc::defaultPadNotes();
            c = true;
        }
    }
    {
        // External gear such as an Analog Rytm listens on notes far below the
        // 35-98 the MPC's NOTE ASSIGN screen offers. The file holds any note
        // 0-127, so the low ones are written here instead.
        Rect r = form.field("Sequential notes");
        Rect b = r.removeFromRight(theme().scaled(110.0f));
        ui.intField(ui.id("seqbase"), r.deflated(1.0f), seqBase_, 0, 127);
        if (ui.button(ui.id("seqgo"), b, "Apply from A01", Ui::ButtonStyle::Ghost)) {
            for (int p = 0; p < mpc::kPads; ++p) prog.padNote[static_cast<std::size_t>(p)] = std::min(127, seqBase_ + p);
            c = true;
            ctx_->notify("pads A01.. now send notes " + std::to_string(seqBase_) + " upwards");
        }
    }
    {
        Rect r = form.field("Transpose all");
        const float w = (r.width - theme().smallPadding * 3) / 4.0f;
        for (int shift : { -12, -1, 1, 12 }) {
            Rect b = r.removeFromLeft(w);
            r.removeFromLeft(theme().smallPadding);
            const std::string label = (shift > 0 ? "+" : "") + std::to_string(shift);
            if (ui.button(ui.id(label), b, label, Ui::ButtonStyle::Ghost)) {
                for (auto& n : prog.padNote) n = std::clamp(n + shift, 0, 127);
                c = true;
            }
        }
    }
    const auto pads = padNames();
    for (int i = 0; i < 2; ++i) {
        auto& s = prog.sliders[static_cast<std::size_t>(i)];
        ui.pushId(static_cast<std::uint64_t>(7000 + i));
        form.header(i == 0 ? "Q-LINK SLIDER 1" : "Q-LINK SLIDER 2");
        c |= form.comboRow("Pad", pads, s.pad);
        c |= enumCombo(form, "Parameter", sliderParams(), s.parameter);
        switch (s.parameter) {
            case mpc::SliderParameter::Tune:
                c |= form.intRow("Low", s.tuneLow, -120, 120);
                c |= form.intRow("High", s.tuneHigh, -120, 120);
                break;
            case mpc::SliderParameter::Filter:
                c |= form.intRow("Low", s.filterLow, -50, 50);
                c |= form.intRow("High", s.filterHigh, -50, 50);
                break;
            case mpc::SliderParameter::Layer:
                c |= form.intRow("Low", s.layerLow, 0, 127);
                c |= form.intRow("High", s.layerHigh, 0, 127);
                break;
            case mpc::SliderParameter::Attack:
                c |= form.intRow("Low", s.attackLow, 0, 100);
                c |= form.intRow("High", s.attackHigh, 0, 100);
                break;
            case mpc::SliderParameter::Decay:
                c |= form.intRow("Low", s.decayLow, 0, 100);
                c |= form.intRow("High", s.decayHigh, 0, 100);
                break;
        }
        ui.popId();
    }
    if (c) modified();
}

} // namespace onethou::app
