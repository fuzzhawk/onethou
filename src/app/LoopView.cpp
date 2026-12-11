#include "LoopView.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"
#include "../platform/FileDialog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace onethou::app {

using acm::ui::theme;
using acm::ui::MouseButton;

LoopView::~LoopView() { join(); }

void LoopView::join() {
    if (worker_.joinable()) worker_.join();
}

void LoopView::loadLoop(const std::string& path) {
    if (path.empty()) return;
    ctx_->player->stop(kTagLoop);
    settings_.sourcePath = path;
    settings_.name = mpc::sanitiseName(acm::pathStem(path), 13);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        preview_.reset();
    }
    builtKey_.clear();
    haveEstimate_ = false;
    startAnalysis();
}

void LoopView::startAnalysis() {
    if (working_.load()) {
        pendingAnalysis_ = true;   // started once the current job ends
        return;
    }
    pendingAnalysis_ = false;
    join();
    working_.store(true);
    const std::string path = settings_.sourcePath;
    const int beatsPerBar = settings_.beatsPerBar;
    worker_ = std::thread([this, path, beatsPerBar] {
        audio::initialiseDecoders();
        std::string error;
        auto buffer = audio::loadAudio(path, &error);
        dsp::TempoEstimate e;
        if (buffer) {
            dsp::TempoOptions o;
            o.beatsPerBar = beatsPerBar;
            e = dsp::estimateTempo(*buffer, acm::pathLeaf(path), o);
        }
        audio::shutdownDecoders();
        std::lock_guard<std::mutex> lock(mutex_);
        estimate_ = e;
        analysisError_ = buffer ? std::string{} : error;
        analysisReady_ = true;
        working_.store(false);
    });
}

std::string LoopView::previewKey() const {
    const auto& s = settings_;
    char text[256];
    std::snprintf(text, sizeof(text), "|%.1f|%d|%d|%d|%d|%d|%d|%.2f|%d|%d|%.1f|%d",
                  std::round(s.bpm * 10.0) / 10.0, s.bars, s.beatsPerBar, s.fitToTempo ? 1 : 0,
                  static_cast<int>(s.layout), static_cast<int>(s.sliceMethod), s.sliceCount, s.sensitivity,
                  s.render.normalise ? 1 : 0, s.render.forceMono ? 1 : 0, s.render.gainDb,
                  s.render.reverse ? 1 : 0);
    return s.sourcePath + text + project::renderKey("", s.render);
}

void LoopView::startPreview() {
    if (working_.load() || settings_.sourcePath.empty()) return;
    join();
    working_.store(true);
    const auto settings = settings_;
    const std::string key = previewKey();
    worker_ = std::thread([this, settings, key] {
        audio::initialiseDecoders();
        auto result = std::make_shared<project::LoopPreview>(project::prepareLoop(settings));
        audio::shutdownDecoders();
        std::lock_guard<std::mutex> lock(mutex_);
        incoming_ = result;
        builtKey_ = key;
        working_.store(false);
    });
}

void LoopView::playSlice(int index) {
    std::shared_ptr<project::LoopPreview> p;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        p = preview_;
    }
    if (!p || !p->audio || index < 0 || index >= static_cast<int>(p->slices.size())) return;
    PlayOptions o;
    o.tag = kTagLoop;
    o.start = p->slices[static_cast<std::size_t>(index)];
    o.end = index + 1 < static_cast<int>(p->slices.size()) ? p->slices[static_cast<std::size_t>(index) + 1] : 0;
    ctx_->player->play(p->audio, o);
}

void LoopView::exportLoop() {
    if (ctx_->job->busy() || settings_.sourcePath.empty()) return;
    const std::string parent = acm::platform::pickFolderDialog(
        ctx_->window, "Export to which folder? (a folder named after the loop is made inside it)",
        ctx_->lastExportFolder);
    if (parent.empty()) return;
    ctx_->lastExportFolder = parent;

    auto settings = settings_;
    settings.name = mpc::sanitiseName(settings.name.empty() ? "LOOP" : settings.name, 13);
    const std::string folder = acm::pathJoin(parent, settings.name);
    auto report = std::make_shared<project::ExportReport>();
    Context* ctx = ctx_;
    const std::string name = settings.name;
    ctx_->onJobDone = [ctx, report, name] {
        ctx->showReport(*report, "Song \"" + name + "\"  -  on the MPC: load " + name + ".PGM and " + name
                                     + ".SEQ from this folder, then press PLAY.");
    };
    ctx_->job->start("Exporting " + name, [settings, folder, report](const auto& progress) {
        *report = project::exportLoop(settings, folder, progress);
        return std::string{};
    });
}

void LoopView::render(const Rect& bounds) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    ui.pushId("loop");

    // Results from the worker.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (analysisReady_) {
            analysisReady_ = false;
            haveEstimate_ = true;
            if (estimate_.bpm > 0.0) {
                settings_.bpm = std::round(estimate_.bpm * 10.0) / 10.0;
                settings_.bars = std::max(1, estimate_.bars);
            }
        }
        if (incoming_) {
            preview_ = incoming_;
            incoming_.reset();
        }
    }

    if (pendingAnalysis_ && !working_.load()) startAnalysis();

    // Rebuild the preview once the settings have been still for a moment.
    const std::string key = previewKey();
    if (key != wantedKey_) {
        wantedKey_ = key;
        idleSeconds_ = 0.0f;
    } else {
        idleSeconds_ += ui.deltaSeconds();
    }
    if (haveEstimate_ && key != builtKey_ && idleSeconds_ > 0.25f && !working_.load()) startPreview();

    std::shared_ptr<project::LoopPreview> preview;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        preview = preview_;
    }

    Rect area = bounds.deflated(t.padding);

    // -- source row ----------------------------------------------------------
    Rect top = area.removeFromTop(t.rowHeight + t.scaled(6.0f));
    {
        Rect openRect = top.removeFromLeft(t.scaled(90.0f));
        if (ui.button(ui.id("open"), openRect, "Open loop...")) {
            const std::string path = acm::platform::openFileDialog(
                ctx_->window, "Open a loop",
                { { "Audio", "*.wav;*.aif;*.aiff;*.mp3;*.m4a;*.flac;*.wma;*.ogg" } });
            if (!path.empty()) loadLoop(path);
        }
        top.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("usesel"), top.removeFromLeft(t.scaled(110.0f)), "Use selected") && onUseSelected)
            onUseSelected();
        top.removeFromLeft(t.padding);
        Rect exportRect = top.removeFromRight(t.scaled(150.0f));
        if (ui.button(ui.id("export"), exportRect, "Export song...", Ui::ButtonStyle::Primary, false,
                      preview && preview->audio && !ctx_->job->busy()))
            exportLoop();
        top.removeFromRight(t.padding);
        ui.label(top, settings_.sourcePath.empty() ? "Drop a loop here, or pick one in the browser"
                                                   : settings_.sourcePath,
                 settings_.sourcePath.empty() ? t.textFaint : t.textDim, t.fontSmall);
    }
    area.removeFromTop(t.padding);

    // -- waveform -------------------------------------------------------------
    Rect wave = area.removeFromTop(std::max(t.scaled(140.0f), area.height * 0.32f));
    d.addRectFilled(wave, t.panelSunken, t.cornerRadiusLarge);
    d.addRect(wave, ui.dragging() && wave.contains(ui.input().mousePosition) ? t.control : t.border, 1.0f,
              t.cornerRadiusLarge);
    if (ui.acceptDrop(wave, "file")) loadLoop(ui.dragPayload());
    if (!ui.input().droppedFiles.empty() && wave.contains(ui.input().dropPosition)
        && audio::isAudioFile(ui.input().droppedFiles.front()))
        loadLoop(ui.input().droppedFiles.front());

    const Rect inner = wave.deflated(t.scaled(4.0f));
    if (preview && preview->audio) {
        const auto& buf = *preview->audio;
        // Bar and beat grid at the stored tempo.
        const double framesPerBeat = 44100.0 * 60.0 / (std::round(settings_.bpm * 10.0) / 10.0);
        const int beats = settings_.bars * settings_.beatsPerBar;
        for (int b = 0; b <= beats; ++b) {
            const double f = b * framesPerBeat;
            if (f > static_cast<double>(buf.frames()) * 1.02) break;
            const float x = inner.x + inner.width * static_cast<float>(f / static_cast<double>(buf.frames()));
            const bool bar = b % settings_.beatsPerBar == 0;
            d.addLine({ x, inner.y }, { x, inner.bottom() }, bar ? t.canvasGridMajor.brightened(1.6f) : t.canvasGridMajor);
            if (bar && b < beats) {
                char label[8];
                std::snprintf(label, sizeof(label), "%d", b / settings_.beatsPerBar + 1);
                d.addText(ui.font(t.fontSmall), { x + 3.0f, inner.y + 2.0f }, t.textFaint, label);
            }
        }
        drawWaveform(d, inner, buf, t.accent);

        // Slices: markers, and click a region to hear it.
        const auto& slices = preview->slices;
        for (std::size_t i = 0; i < slices.size(); ++i) {
            const float x0 = inner.x + inner.width * static_cast<float>(static_cast<double>(slices[i]) / buf.frames());
            const float x1 = i + 1 < slices.size()
                           ? inner.x + inner.width * static_cast<float>(static_cast<double>(slices[i + 1]) / buf.frames())
                           : inner.right();
            const Rect region{ x0, inner.y, x1 - x0, inner.height };
            if (settings_.layout == project::LoopLayout::Chopped) {
                d.addLine({ x0, inner.y }, { x0, inner.bottom() }, t.control, 1.5f);
                char label[16];
                std::snprintf(label, sizeof(label), "%s", mpc::padLabel(static_cast<int>(i)).c_str());
                d.addText(ui.font(t.fontSmall), { x0 + 3.0f, inner.bottom() - t.smallRowHeight }, t.control, label);
                if (ui.hovering(region)) {
                    d.addRectFilled(region, t.control.withAlpha(0.08f));
                    if (ui.input().mousePressed[static_cast<int>(MouseButton::Left)] && !ui.pointerCaptured())
                        playSlice(static_cast<int>(i));
                }
            } else if (ui.hovering(region) && ui.input().mousePressed[static_cast<int>(MouseButton::Left)]
                       && !ui.pointerCaptured()) {
                playSlice(0);
            }
        }
        const std::int64_t pos = ctx_->player->position(kTagLoop);
        if (pos >= 0) {
            const float x = inner.x + inner.width * static_cast<float>(static_cast<double>(pos) / buf.frames());
            d.addLine({ x, inner.y }, { x, inner.bottom() }, t.text, 1.5f);
        }
    } else {
        const char* message = settings_.sourcePath.empty() ? "Drop a loop here"
                            : !analysisError_.empty() ? analysisError_.c_str()
                            : "analysing...";
        d.addTextClipped(ui.font(t.fontUi), inner, analysisError_.empty() ? t.textFaint : t.danger, message,
                         DrawList::Align::Centre);
    }
    if (working_.load()) {
        Rect badge{ wave.right() - t.scaled(110.0f), wave.y + t.scaled(6.0f), t.scaled(100.0f), t.smallRowHeight };
        ui.label(badge, "working...", t.warning, t.fontSmall, DrawList::Align::Right);
    }
    area.removeFromTop(t.padding);

    // -- transport --------------------------------------------------------------
    {
        Rect row = area.removeFromTop(t.rowHeight + t.scaled(6.0f));
        const bool playing = ctx_->player->playing(kTagLoop);
        if (ui.button(ui.id("play"), row.removeFromLeft(t.scaled(120.0f)), playing ? "Stop" : "Play looped",
                      Ui::ButtonStyle::Toggle, playing, preview && preview->audio != nullptr)) {
            if (playing) {
                ctx_->player->stop(kTagLoop);
            } else if (preview && preview->audio) {
                PlayOptions o;
                o.tag = kTagLoop;
                o.loop = true;
                ctx_->player->play(preview->audio, o);
            }
        }
        row.removeFromLeft(t.padding);
        if (haveEstimate_) {
            char text[200];
            if (estimate_.bpm > 0.0)
                std::snprintf(text, sizeof(text),
                              "Detected %.2f bpm, %d bar%s (from %s; onsets say %.1f)   -   %s",
                              estimate_.bpm, estimate_.bars, estimate_.bars == 1 ? "" : "s", estimate_.source.c_str(),
                              estimate_.onsetBpm,
                              preview && preview->audio ? formatSeconds(preview->audio->durationSeconds()).c_str() : "");
            else
                std::snprintf(text, sizeof(text), "No tempo found: set BPM and bars by hand.");
            ui.label(row, text, t.textDim, t.fontSmall);
        }
    }
    area.removeFromTop(t.padding);

    // -- settings -------------------------------------------------------------
    const float colW = std::min(t.scaled(380.0f), (area.width - t.padding) * 0.5f);
    Form left(ui, area.removeFromLeft(colW), 130.0f);
    area.removeFromLeft(t.padding * 2);
    Form right(ui, area.withWidth(colW), 130.0f);

    left.header("TEMPO");
    left.doubleRow("BPM", settings_.bpm, 30.0, 300.0, "%.1f");
    left.intRow("Bars", settings_.bars, 1, 999);
    left.intRow("Beats per bar", settings_.beatsPerBar, 1, 16);
    {
        Rect r = left.row();
        r.removeFromLeft(left.labelWidth);
        const float w = (r.width - t.smallPadding * 2) / 3.0f;
        if (ui.button(ui.id("half"), r.removeFromLeft(w), "Half tempo")) {
            settings_.bpm = std::max(30.0, settings_.bpm / 2.0);
            settings_.bars = std::max(1, settings_.bars / 2);
        }
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("double"), r.removeFromLeft(w), "Double tempo")) {
            settings_.bpm = std::min(300.0, settings_.bpm * 2.0);
            settings_.bars *= 2;
        }
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("redetect"), r.removeFromLeft(w), "Detect again", Ui::ButtonStyle::Normal, false,
                      !settings_.sourcePath.empty() && !working_.load()))
            startAnalysis();
    }
    left.checkRow("Fit loop to tempo exactly", settings_.fitToTempo);
    {
        Rect r = left.row(t.smallRowHeight * 2.0f);
        r.removeFromLeft(left.labelWidth);
        ui.label(r.removeFromTop(t.smallRowHeight), "Resamples by a hair so the loop lasts exactly", t.textFaint, t.fontSmall);
        ui.label(r, "the bars at this tempo and never drifts.", t.textFaint, t.fontSmall);
    }

    left.header("AUDIO");
    left.checkRow("Normalise", settings_.render.normalise);
    left.checkRow("Make mono (saves memory)", settings_.render.forceMono);
    left.floatRow("Gain (dB)", settings_.render.gainDb, -24.0f, 24.0f, "%.1f");

    right.header("LAYOUT");
    {
        int layout = static_cast<int>(settings_.layout);
        if (right.comboRow("Mode", { "Whole loop on one pad", "Chopped across pads" }, layout))
            settings_.layout = static_cast<project::LoopLayout>(layout);
    }
    if (settings_.layout == project::LoopLayout::Chopped) {
        int method = static_cast<int>(settings_.sliceMethod);
        if (right.comboRow("Slice at", { "Transients", "Equal divisions" }, method))
            settings_.sliceMethod = static_cast<project::SliceMethod>(method);
        right.intRow(settings_.sliceMethod == project::SliceMethod::Equal ? "Slices" : "Max slices",
                     settings_.sliceCount, 2, 64);
        if (settings_.sliceMethod == project::SliceMethod::Transients) {
            if (right.sliderRow("Sensitivity", sensitivity_, 0, 100))
                settings_.sensitivity = static_cast<float>(sensitivity_) / 100.0f;
        }
        {
            std::vector<std::string> groups{ "Off" };
            for (int g = 1; g <= 32; ++g) groups.push_back(std::to_string(g));
            right.comboRow("Mute group", groups, settings_.muteGroup);
        }
        if (preview) {
            Rect r = right.row(t.smallRowHeight);
            char text[96];
            std::snprintf(text, sizeof(text), "%zu slices on pads A01-%s. Click a slice to hear it.",
                          preview->slices.size(), mpc::padLabel(static_cast<int>(preview->slices.size()) - 1).c_str());
            ui.label(r, text, t.textFaint, t.fontSmall);
        }
    }
    right.checkRow("Mono voice overlap", settings_.monoVoices);

    right.header("EXPORT");
    {
        std::string name = settings_.name;
        if (right.textRow("Name", name, "loop name")) settings_.name = mpc::sanitiseName(name, 13);
    }
    {
        Rect r = right.row(t.smallRowHeight * 3.0f);
        ui.label(r.removeFromTop(t.smallRowHeight), "Writes NAME.PGM, NAME.SEQ and the WAVs into one folder.", t.textFaint, t.fontSmall);
        ui.label(r.removeFromTop(t.smallRowHeight), "On the MPC: load the program and the sequence,", t.textFaint, t.fontSmall);
        ui.label(r, "then press PLAY START. Track 1 plays the loop on repeat.", t.textFaint, t.fontSmall);
    }

    ui.popId();
}

} // namespace onethou::app
