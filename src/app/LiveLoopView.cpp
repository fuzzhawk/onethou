#include "LiveLoopView.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"
#include "../dsp/Tempo.h"
#include "../platform/FileDialog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace onethou::app {

using acm::ui::theme;

namespace {
int count(const project::LiveLoopSettings& s) { return static_cast<int>(s.loops.size()); }
double rounded(double bpm) { return std::round(bpm * 10.0) / 10.0; }
}

LiveLoopView::~LiveLoopView() {
    if (worker_.joinable()) worker_.join();
}

void LiveLoopView::addLoop(const std::string& path) {
    if (path.empty() || !audio::isAudioFile(path)) return;
    if (count(settings_) >= project::kMaxLiveLoops) {
        ctx_->notify("16 loops at most: one per pad in bank A (TRACK MUTE shows tracks 1-16)", true);
        return;
    }
    project::LiveLoop loop;
    loop.path = path;
    loop.name = mpc::smartName(acm::pathStem(path));
    loop.bars = 0;   // filled in by the analysis
    settings_.loops.push_back(loop);
    errors_.emplace_back();
    muted_[static_cast<std::size_t>(count(settings_) - 1)] = false;
    if (settings_.loops.size() == 1 && settings_.name == "LIVE")
        settings_.name = mpc::smartName(acm::pathStem(path), 13);
    std::lock_guard<std::mutex> lock(mutex_);
    toAnalyse_.push_back(path);
}

void LiveLoopView::addOneShot(const project::Kit& kit, int pad) {
    if (pad < 0 || pad >= mpc::kPads) return;
    project::LiveOneShot shot;
    shot.settings = kit.program.pads[static_cast<std::size_t>(pad)];
    shot.sources = kit.sources[static_cast<std::size_t>(pad)];
    bool any = false;
    for (const auto& s : shot.sources) any |= !s.empty();
    if (!any) {
        ctx_->notify("that pad has no sample", true);
        return;
    }
    shot.pad = project::freeLivePad(settings_, pad);
    if (shot.pad < 0) {
        ctx_->notify("every pad is in use", true);
        return;
    }
    settings_.oneShots.push_back(shot);
    ctx_->notify(mpc::padLabel(pad) + " sent to LIVE LOOPS as pad " + mpc::padLabel(shot.pad));
}

void LiveLoopView::playOneShot(int index) {
    if (index < 0 || index >= static_cast<int>(settings_.oneShots.size())) return;
    const auto& shot = settings_.oneShots[static_cast<std::size_t>(index)];
    bool first = true;
    for (int l = 0; l < mpc::kLayers; ++l) {
        const auto& src = shot.sources[static_cast<std::size_t>(l)];
        if (src.empty()) continue;
        auto buffer = ctx_->cache->request(src.path);
        if (!buffer) continue;
        const auto& layer = shot.settings.layers[static_cast<std::size_t>(l)];
        PlayOptions o;
        o.tag = kTagPreview;
        o.exclusive = first;
        first = false;
        float gain = std::pow(10.0f, src.render.gainDb / 20.0f);
        if (src.render.normalise) {
            const float peak = dsp::peakOf(*buffer);
            if (peak > 1e-6f) gain *= std::pow(10.0f, src.render.normaliseDb / 20.0f) / peak;
        }
        o.gain = gain * (layer.level / 100.0f) * (shot.settings.mixerLevel / 100.0f);
        o.pan = (shot.settings.mixerPan - 50) / 50.0f;
        o.cents = layer.tuning;
        o.start = src.render.trimStart;
        o.end = src.render.trimEnd;
        o.reverse = src.render.reverse;
        o.fadeInMs = src.render.fadeInMs;
        o.fadeOutMs = src.render.fadeOutMs;
        ctx_->player->play(buffer, o);
    }
}

void LiveLoopView::drawOneShots(Rect area) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    auto& shots = settings_.oneShots;

    Rect head = area.removeFromTop(t.smallRowHeight);
    ui.label(head, "ONE-SHOTS FOR FINGER DRUMMING  (use \"Send to live\" on a pad in the Kit tab)", t.textDim,
             t.fontSmall);
    area.removeFromTop(t.smallPadding);
    d.addRectFilled(area, t.panelSunken, t.cornerRadiusLarge);
    if (shots.empty()) {
        d.addTextClipped(ui.font(t.fontUi), area, t.textFaint,
                         "No one-shots yet. In KIT BUILDER pick a pad and press \"Send to live\".",
                         DrawList::Align::Centre);
        return;
    }
    std::vector<std::string> padNames;
    for (int p = 0; p < mpc::kPads; ++p) padNames.push_back(mpc::padLabel(p));

    const float rowH = t.rowHeight + t.scaled(8.0f);
    Rect list = ui.beginScroll(ui.id("shots"), area, rowH * static_cast<float>(shots.size()) + t.padding);
    int remove = -1;
    for (int i = 0; i < static_cast<int>(shots.size()); ++i) {
        ui.pushId(1000 + i);
        auto& shot = shots[static_cast<std::size_t>(i)];
        Rect r = list.removeFromTop(rowH).deflated(t.scaled(3.0f));
        d.addRectFilled(r, i % 2 ? t.panel : t.panelRaised, t.cornerRadius);
        r = r.deflated(t.scaled(2.0f));

        // Pad: any pad that is not a loop's or another one-shot's.
        bool clash = project::isLoopPad(settings_, shot.pad);
        for (int j = 0; j < static_cast<int>(shots.size()); ++j)
            clash |= j != i && shots[static_cast<std::size_t>(j)].pad == shot.pad;
        int padIndex = std::clamp(shot.pad, 0, mpc::kPads - 1);
        if (ui.combo(ui.id("pad"), r.removeFromLeft(t.scaled(70.0f)), padNames, padIndex)) shot.pad = padIndex;
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("play"), r.removeFromLeft(t.scaled(50.0f)), "Play")) playOneShot(i);
        r.removeFromLeft(t.padding);
        if (ui.button(ui.id("x"), r.removeFromRight(t.scaled(30.0f)), "x", Ui::ButtonStyle::Danger)) remove = i;
        r.removeFromRight(t.padding);

        int layers = 0;
        for (const auto& s : shot.sources) layers += s.empty() ? 0 : 1;
        char info[160];
        std::snprintf(info, sizeof(info), "%s%s%s", layers > 1 ? (std::to_string(layers) + " layers  ").c_str() : "",
                      shot.settings.muteGroup > 0 ? ("mute group " + std::to_string(shot.settings.muteGroup) + "  ").c_str() : "",
                      clash ? (project::isLoopPad(settings_, shot.pad) ? "pad used by a loop: pick another"
                                                                         : "pad used twice: pick another")
                            : "");
        Rect infoRect = r.removeFromRight(std::min(r.width * 0.5f, t.scaled(260.0f)));
        ui.label(infoRect, info, clash ? t.danger : t.textFaint, t.fontSmall, DrawList::Align::Right);
        ui.label(r, shot.label(), t.text, t.fontSmall);
        ui.popId();
    }
    ui.endScroll();
    if (remove >= 0) shots.erase(shots.begin() + remove);
}

void LiveLoopView::removeLoop(int index) {
    if (index < 0 || index >= count(settings_)) return;
    stopMix();
    settings_.loops.erase(settings_.loops.begin() + index);
    errors_.erase(errors_.begin() + index);
    for (int i = index; i + 1 < project::kMaxLiveLoops; ++i)
        muted_[static_cast<std::size_t>(i)] = muted_[static_cast<std::size_t>(i) + 1];
}

void LiveLoopView::moveLoop(int from, int to) {
    if (from < 0 || to < 0 || from >= count(settings_) || to >= count(settings_)) return;
    stopMix();
    std::swap(settings_.loops[static_cast<std::size_t>(from)], settings_.loops[static_cast<std::size_t>(to)]);
    std::swap(errors_[static_cast<std::size_t>(from)], errors_[static_cast<std::size_t>(to)]);
    std::swap(muted_[static_cast<std::size_t>(from)], muted_[static_cast<std::size_t>(to)]);
}

std::string LiveLoopView::mixKey() const {
    std::string key;
    char text[64];
    std::snprintf(text, sizeof(text), "%.1f|%d|%d|%d", rounded(settings_.bpm), settings_.beatsPerBar,
                  settings_.normalise ? 1 : 0, settings_.forceMono ? 1 : 0);
    key = text;
    for (const auto& l : settings_.loops) {
        std::snprintf(text, sizeof(text), "|%d|%.1f|", l.bars, l.levelDb);
        key += text + l.path;
    }
    return key;
}

// Starts the next piece of background work, if the worker is free.
void LiveLoopView::pumpWorker() {
    if (working_.load()) return;
    if (worker_.joinable()) worker_.join();

    std::string path;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!toAnalyse_.empty()) {
            path = toAnalyse_.front();
            toAnalyse_.pop_front();
        }
    }
    if (!path.empty()) {
        working_.store(true);
        analysing_ = path;
        const int beats = settings_.beatsPerBar;
        worker_ = std::thread([this, path, beats] {
            audio::initialiseDecoders();
            Analysis a;
            a.path = path;
            std::string error;
            if (auto buffer = audio::loadAudio(path, &error)) {
                dsp::TempoOptions o;
                o.beatsPerBar = beats;
                const auto e = dsp::estimateTempo(*buffer, acm::pathLeaf(path), o);
                a.bpm = e.bpm;
                a.bars = e.bpm > 0.0 ? e.bars : 0;
                a.seconds = buffer->durationSeconds();
            } else {
                a.error = error;
            }
            audio::shutdownDecoders();
            std::lock_guard<std::mutex> lock(mutex_);
            analysed_.push_back(a);
            working_.store(false);
        });
        return;
    }

    if (wantMix_) {
        wantMix_ = false;
        analysing_.clear();
        working_.store(true);
        const auto settings = settings_;
        const std::string key = mixKey();
        worker_ = std::thread([this, settings, key] {
            audio::initialiseDecoders();
            std::vector<audio::SamplePtr> rendered;
            for (const auto& loop : settings.loops) rendered.push_back(project::renderLiveLoop(loop, settings));
            audio::shutdownDecoders();
            std::lock_guard<std::mutex> lock(mutex_);
            mix_ = std::move(rendered);
            mixBuiltKey_ = key;
            mixReady_ = true;
            working_.store(false);
        });
    }
}

void LiveLoopView::startMix() {
    if (settings_.loops.empty()) return;
    if (mixBuiltKey_ != mixKey()) {
        wantMix_ = true;   // played once it has been rendered
        return;
    }
    stopMix();
    std::vector<std::pair<SamplePtr, PlayOptions>> voices;
    for (int i = 0; i < count(settings_) && i < static_cast<int>(mix_.size()); ++i) {
        if (!mix_[static_cast<std::size_t>(i)]) continue;
        PlayOptions o;
        o.tag = kTagLive + i;
        o.loop = true;
        o.gain = muted_[static_cast<std::size_t>(i)] ? 0.0f : 1.0f;
        voices.emplace_back(mix_[static_cast<std::size_t>(i)], o);
    }
    ctx_->player->stop(kTagPreview);
    ctx_->player->stop(kTagLoop);
    ctx_->player->playTogether(voices);
    playingKey_ = mixBuiltKey_;
}

void LiveLoopView::stopMix() {
    wantMix_ = false;
    for (int i = 0; i < project::kMaxLiveLoops; ++i) ctx_->player->stop(kTagLive + i);
    playingKey_.clear();
}

void LiveLoopView::applyMutes() {
    for (int i = 0; i < count(settings_); ++i)
        ctx_->player->setGain(kTagLive + i, muted_[static_cast<std::size_t>(i)] ? 0.0f : 1.0f);
}

void LiveLoopView::exportLoops() {
    if (ctx_->job->busy() || settings_.loops.empty()) return;
    for (const auto& l : settings_.loops)
        if (l.bars <= 0) {
            ctx_->notify("wait for the analysis to finish, or set the bars of every loop", true);
            return;
        }
    const std::string parent = acm::platform::pickFolderDialog(
        ctx_->window, "Export to which folder? (a folder named after the song is made inside it)",
        ctx_->lastExportFolder);
    if (parent.empty()) return;
    ctx_->lastExportFolder = parent;

    auto settings = settings_;
    settings.name = mpc::smartName(settings.name.empty() ? "LIVE" : settings.name, 13);
    const std::string folder = acm::pathJoin(parent, settings.name);
    auto report = std::make_shared<project::ExportReport>();
    Context* ctx = ctx_;
    const std::string name = settings.name;
    const int loops = count(settings);
    ctx_->onJobDone = [ctx, report, name, loops] {
        ctx->showReport(*report, "Live loops \"" + name + "\"  -  on the MPC: load " + name + ".PGM, then " + name
                                     + ".SEQ, press PLAY START, then TRACK MUTE. Pads A01-"
                                     + mpc::padLabel(loops - 1) + " switch the loops on and off.");
    };
    ctx_->job->start("Exporting " + name, [settings, folder, report](const auto& progress) {
        *report = project::exportLiveLoops(settings, folder, progress);
        return std::string{};
    });
}

void LiveLoopView::drawPadGrid(const Rect& area) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    const float gap = t.smallPadding;
    const float size = std::min((area.width - gap * 3) / 4.0f, (area.height - gap * 3) / 4.0f);
    const bool playing = !playingKey_.empty();
    // MPC layout: pad 1 bottom left, pad 13 top left.
    for (int i = 0; i < 16; ++i) {
        const int row = 3 - i / 4;
        const int col = i % 4;
        const Rect r{ area.x + col * (size + gap), area.y + row * (size + gap), size, size };
        const bool used = i < count(settings_);
        const bool on = used && !muted_[static_cast<std::size_t>(i)];
        Colour fill = !used ? t.panelSunken : on ? t.accent.withAlpha(playing ? 0.55f : 0.30f) : t.panelRaised;
        bool hovered = false, held = false;
        ui.pushId(i);
        const bool clicked = used && ui.buttonBehaviour(ui.id("pad"), r, hovered, held);
        ui.popId();
        if (hovered) fill = fill.brightened(1.15f);
        d.addRectFilled(r, fill, t.cornerRadiusLarge);
        d.addRect(r, on ? t.accent : t.border, 1.0f, t.cornerRadiusLarge);
        char label[8];
        std::snprintf(label, sizeof(label), "%d", i + 1);
        d.addText(ui.font(t.fontSmall), { r.x + 5.0f, r.y + 4.0f }, used ? t.text : t.textFaint, label);
        if (!used) {
            for (const auto& shot : settings_.oneShots)
                if (shot.pad == i)
                    d.addTextClipped(ui.font(t.fontSmall), r.deflated(5.0f), t.textFaint, "1-shot",
                                     DrawList::Align::Centre);
        }
        if (used) {
            const auto& name = settings_.loops[static_cast<std::size_t>(i)].name;
            d.addTextClipped(ui.font(t.fontSmall), r.deflated(5.0f), on ? t.text : t.textFaint, name,
                             DrawList::Align::Centre);
            d.addTextClipped(ui.font(t.fontSmall), r.deflated(5.0f).removeFromBottom(t.smallRowHeight),
                             on ? t.accent : t.textFaint, on ? "ON" : "MUTED", DrawList::Align::Centre);
        }
        if (clicked) {
            muted_[static_cast<std::size_t>(i)] = !muted_[static_cast<std::size_t>(i)];
            applyMutes();
        }
    }
}

void LiveLoopView::render(const Rect& bounds) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    ui.pushId("live");

    // Results from the worker.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& a : analysed_) {
            for (int i = 0; i < count(settings_); ++i) {
                auto& loop = settings_.loops[static_cast<std::size_t>(i)];
                if (loop.path != a.path || loop.bars > 0 || !errors_[static_cast<std::size_t>(i)].empty()) continue;
                errors_[static_cast<std::size_t>(i)] = a.error;
                loop.detectedBpm = a.bpm > 0.0 ? rounded(a.bpm) : 0.0;
                loop.sourceSeconds = a.seconds;
                if (tempoFromLoop_ && i == 0 && a.bpm > 0.0) settings_.bpm = rounded(a.bpm);
                // The whole number of bars nearest the loop's length at the song tempo.
                const double barSeconds = settings_.beatsPerBar * 60.0 / rounded(settings_.bpm);
                loop.bars = a.seconds > 0.0 ? std::clamp(static_cast<int>(std::lround(a.seconds / barSeconds)), 1, 64) : 1;
                break;
            }
        }
        analysed_.clear();
    }
    pumpWorker();
    bool justRendered = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (mixReady_) {
            mixReady_ = false;
            justRendered = true;
        }
    }
    if (justRendered) startMix();
    if (!playingKey_.empty() && playingKey_ != mixKey()) {
        // Something changed under the mix: rebuild and carry on playing.
        stopMix();
        wantMix_ = true;
    }

    // Files dropped from Explorer.
    if (!ui.input().droppedFiles.empty() && bounds.contains(ui.input().dropPosition))
        for (const auto& f : ui.input().droppedFiles) addLoop(f);
    if (ui.acceptDrop(bounds, "file")) addLoop(ui.dragPayload());

    Rect area = bounds.deflated(t.padding);
    const bool busy = working_.load();
    const bool playing = !playingKey_.empty();

    // -- top row -----------------------------------------------------------------
    Rect top = area.removeFromTop(t.rowHeight + t.scaled(6.0f));
    {
        if (ui.button(ui.id("add"), top.removeFromLeft(t.scaled(100.0f)), "Add loop...", Ui::ButtonStyle::Normal,
                      false, count(settings_) < project::kMaxLiveLoops)) {
            const std::string path = acm::platform::openFileDialog(
                ctx_->window, "Add a loop", { { "Audio", "*.wav;*.aif;*.aiff;*.mp3;*.m4a;*.flac;*.wma;*.ogg" } });
            if (!path.empty()) addLoop(path);
        }
        top.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("usesel"), top.removeFromLeft(t.scaled(110.0f)), "Use selected") && onUseSelected)
            onUseSelected();
        top.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("clear"), top.removeFromLeft(t.scaled(80.0f)), "Clear all", Ui::ButtonStyle::Normal, false,
                      !settings_.loops.empty() || !settings_.oneShots.empty())) {
            stopMix();
            settings_.loops.clear();
            settings_.oneShots.clear();
            errors_.clear();
            muted_.fill(false);
            tempoFromLoop_ = true;
        }
        top.removeFromLeft(t.padding);
        const bool waiting = wantMix_ || (busy && analysing_.empty());
        if (ui.button(ui.id("play"), top.removeFromLeft(t.scaled(130.0f)),
                      playing ? "Stop" : waiting ? "Rendering..." : "Play mix", Ui::ButtonStyle::Toggle, playing,
                      !settings_.loops.empty())) {
            if (playing || wantMix_) stopMix();
            else startMix();
        }
        Rect exportRect = top.removeFromRight(t.scaled(150.0f));
        if (ui.button(ui.id("export"), exportRect, "Export live set...", Ui::ButtonStyle::Primary, false,
                      !settings_.loops.empty() && !ctx_->job->busy()))
            exportLoops();
        top.removeFromRight(t.padding);
        if (busy)
            ui.label(top, analysing_.empty() ? "rendering the mix..." : "analysing " + acm::pathLeaf(analysing_),
                     t.warning, t.fontSmall);
    }
    // The worker sets analysing_ only while analysing.
    if (!busy) analysing_.clear();
    area.removeFromTop(t.padding);

    // -- right column: pads and settings --------------------------------------------
    Rect side = area.removeFromRight(std::min(t.scaled(360.0f), area.width * 0.42f));
    area.removeFromRight(t.padding * 2);
    {
        ui.label(side.removeFromTop(t.smallRowHeight), "TRACK MUTE  (click a pad to mute it, as on the MPC)",
                 t.textDim, t.fontSmall);
        side.removeFromTop(t.smallPadding);
        Rect grid = side.removeFromTop(std::min(side.width, t.scaled(250.0f)));
        drawPadGrid(grid.withWidth(std::min(grid.width, grid.height)));
        side.removeFromTop(t.padding);

        Form f(ui, side, 120.0f);
        f.header("SONG");
        {
            std::string name = settings_.name;
            if (f.textRow("Name", name, "song name")) settings_.name = mpc::sanitiseName(name, 13);
        }
        if (f.doubleRow("BPM", settings_.bpm, 30.0, 300.0, "%.1f")) tempoFromLoop_ = false;
        f.intRow("Beats per bar", settings_.beatsPerBar, 1, 16);
        f.checkRow("Normalise each loop", settings_.normalise);
        f.checkRow("Make mono (saves memory)", settings_.forceMono);
        {
            Rect r = f.row(t.smallRowHeight);
            const int bars = project::liveSequenceBars(settings_);
            const double seconds = bars * settings_.beatsPerBar * 60.0 / rounded(settings_.bpm);
            char text[128];
            std::snprintf(text, sizeof(text), "Sequence: %d bar%s (%s), loops on repeat", bars, bars == 1 ? "" : "s",
                          formatSeconds(seconds).c_str());
            ui.label(r, text, t.textDim, t.fontSmall);
        }
        {
            std::uint64_t bytes = 0;
            for (const auto& l : settings_.loops)
                bytes += static_cast<std::uint64_t>(std::max(1, l.bars) * settings_.beatsPerBar * 60.0
                                                    / rounded(settings_.bpm) * 44100.0 * 2.0
                                                    * (settings_.forceMono ? 1.0 : 2.0));
            Rect r = f.row(t.smallRowHeight);
            ui.label(r, "Sample memory: about " + formatBytes(bytes) + " (stereo loops count double)",
                     bytes > 30u * 1024u * 1024u ? t.warning : t.textFaint, t.fontSmall);
        }
        Rect help = f.row(t.smallRowHeight * 4.0f);
        const char* lines[] = { "Loop 1 = pad A01 = track 1, loop 2 = A02 = track 2 ...",
                                "On the MPC: load NAME.PGM, then NAME.SEQ, PLAY START,",
                                "then press TRACK MUTE. A mute is heard from that",
                                "loop's next pass, so short loops switch faster." };
        for (const char* line : lines) ui.label(help.removeFromTop(t.smallRowHeight), line, t.textFaint, t.fontSmall);
    }

    // -- one-shots below the loops ------------------------------------------------
    {
        const float h = settings_.oneShots.empty() ? t.scaled(80.0f)
                                                   : std::min(area.height * 0.4f,
                                                              t.smallRowHeight + t.smallPadding + t.padding
                                                                  + (t.rowHeight + t.scaled(8.0f))
                                                                        * static_cast<float>(settings_.oneShots.size() + 1));
        drawOneShots(area.removeFromBottom(std::max(h, t.scaled(80.0f))));
        area.removeFromBottom(t.padding);
    }

    // -- loop list --------------------------------------------------------------
    {
        Rect header = area.removeFromTop(t.smallRowHeight);
        const float cPad = t.scaled(40.0f), cBpm = t.scaled(70.0f), cBars = t.scaled(70.0f), cLevel = t.scaled(70.0f),
                    cFit = t.scaled(60.0f), cTools = t.scaled(96.0f);
        const auto columns = [&](Rect r, auto&& fn) {
            Rect pad = r.removeFromLeft(cPad);
            Rect tools = r.removeFromRight(cTools);
            Rect fit = r.removeFromRight(cFit);
            Rect level = r.removeFromRight(cLevel);
            Rect bars = r.removeFromRight(cBars);
            Rect bpm = r.removeFromRight(cBpm);
            fn(pad, r, bpm, bars, level, fit, tools);
        };
        columns(header, [&](Rect pad, Rect name, Rect bpm, Rect bars, Rect level, Rect fit, Rect) {
            ui.label(pad, "PAD", t.textFaint, t.fontSmall);
            ui.label(name, "LOOP  (name on the MPC / file)", t.textFaint, t.fontSmall);
            ui.label(bpm, "FOUND", t.textFaint, t.fontSmall);
            ui.label(bars, "BARS", t.textFaint, t.fontSmall);
            ui.label(level, "LEVEL dB", t.textFaint, t.fontSmall);
            ui.label(fit, "SPEED", t.textFaint, t.fontSmall);
        });
        area.removeFromTop(t.smallPadding);

        d.addRectFilled(area, t.panelSunken, t.cornerRadiusLarge);
        if (settings_.loops.empty()) {
            d.addTextClipped(ui.font(t.fontUi), area, t.textFaint,
                             "Drop up to 16 loops here (or double-click them in the browser)", DrawList::Align::Centre);
        }
        const float rowH = t.rowHeight * 2.0f + t.smallPadding;
        Rect list = ui.beginScroll(ui.id("list"), area, rowH * static_cast<float>(count(settings_)) + t.padding);
        int remove = -1, moveFrom = -1, moveTo = -1;
        for (int i = 0; i < count(settings_); ++i) {
            ui.pushId(i);
            auto& loop = settings_.loops[static_cast<std::size_t>(i)];
            Rect r = list.removeFromTop(rowH).deflated(t.scaled(3.0f));
            const bool on = !muted_[static_cast<std::size_t>(i)];
            d.addRectFilled(r, i % 2 ? t.panel : t.panelRaised, t.cornerRadius);
            columns(r, [&](Rect pad, Rect name, Rect bpm, Rect bars, Rect level, Rect fit, Rect tools) {
                if (ui.button(ui.id("mute"), pad.deflated(t.scaled(3.0f)), mpc::padLabel(i), Ui::ButtonStyle::Toggle,
                              on)) {
                    muted_[static_cast<std::size_t>(i)] = !on;
                    applyMutes();
                }
                Rect n = name.deflated(t.scaled(3.0f));
                std::string text = loop.name;
                if (ui.textField(ui.id("name"), n.removeFromTop(t.rowHeight), text, "name"))
                    loop.name = mpc::sanitiseName(text);
                const auto& err = errors_[static_cast<std::size_t>(i)];
                if (err.empty()) {
                    // The 7-character name TRACK MUTE shows for this loop.
                    const std::string track = "track \"" + mpc::smartName(loop.name, mpc::kMaxTrackNameLength) + "\"  ";
                    Rect tr = n.removeFromLeft(ui.font(t.fontSmall).textWidth(track) + 2.0f);
                    ui.label(tr, track, t.textDim, t.fontSmall);
                }
                ui.label(n, err.empty() ? acm::pathLeaf(loop.path) : err, err.empty() ? t.textFaint : t.danger,
                         t.fontSmall);

                Rect b = bpm.deflated(t.scaled(3.0f)).withHeight(t.rowHeight);
                char found[32];
                if (loop.bars <= 0) std::snprintf(found, sizeof(found), "...");
                else if (loop.detectedBpm > 0.0) std::snprintf(found, sizeof(found), "%.1f", loop.detectedBpm);
                else std::snprintf(found, sizeof(found), "?");
                ui.label(b, found, t.textDim, t.fontSmall);

                double barsValue = std::max(0, loop.bars);
                if (numberField(ui, ui.id("bars"), bars.deflated(t.scaled(3.0f)).withHeight(t.rowHeight), barsValue,
                                1.0, 64.0, "%.0f"))
                    loop.bars = static_cast<int>(barsValue);
                double levelValue = loop.levelDb;
                if (numberField(ui, ui.id("level"), level.deflated(t.scaled(3.0f)).withHeight(t.rowHeight),
                                levelValue, -24.0, 12.0, "%.1f"))
                    loop.levelDb = static_cast<float>(levelValue);

                Rect fr = fit.deflated(t.scaled(3.0f)).withHeight(t.rowHeight);
                const double stretch = project::liveStretch(loop, settings_);
                if (stretch > 0.0) {
                    // The speed the loop plays at once fitted, from its own tempo and bars.
                    const double pct = (stretch - 1.0) * 100.0;
                    char s[32];
                    std::snprintf(s, sizeof(s), "%+.1f%%", pct);
                    ui.label(fr, s, std::abs(pct) > 3.0 ? t.warning : t.textDim, t.fontSmall);
                } else {
                    ui.label(fr, "-", t.textFaint, t.fontSmall);
                }

                Rect tr = tools.deflated(t.scaled(3.0f)).withHeight(t.rowHeight);
                const float w = (tr.width - t.smallPadding * 2) / 3.0f;
                if (ui.button(ui.id("up"), tr.removeFromLeft(w), "^", Ui::ButtonStyle::Normal, false, i > 0)) {
                    moveFrom = i;
                    moveTo = i - 1;
                }
                tr.removeFromLeft(t.smallPadding);
                if (ui.button(ui.id("down"), tr.removeFromLeft(w), "v", Ui::ButtonStyle::Normal, false,
                              i + 1 < count(settings_))) {
                    moveFrom = i;
                    moveTo = i + 1;
                }
                tr.removeFromLeft(t.smallPadding);
                if (ui.button(ui.id("x"), tr, "x", Ui::ButtonStyle::Danger)) remove = i;
            });
            ui.popId();
        }
        ui.endScroll();
        if (remove >= 0) removeLoop(remove);
        if (moveFrom >= 0) moveLoop(moveFrom, moveTo);
    }

    ui.popId();
}

} // namespace onethou::app
