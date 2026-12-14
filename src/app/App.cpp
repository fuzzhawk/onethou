#include "App.h"

#include "../core/AppPaths.h"
#include "../core/FileIo.h"
#include "../core/Json.h"
#include "../platform/FileDialog.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace onethou::app {

using acm::ui::theme;
namespace key = acm::ui::key;

App::App() = default;

App::~App() {
    saveSettings();
    player_.close();
}

bool App::initialise() {
    acm::paths::ensureDirectories();
    audio::initialiseDecoders();

    if (!window_.create("onethou - MPC1000 program builder", 1440, 900)) {
        error_ = "could not create the window";
        return false;
    }
    if (!renderer_.initialise(window_.handle(), window_.width(), window_.height())) {
        error_ = renderer_.errorText();
        return false;
    }
    acm::ui::registerThemeFonts(fonts_, window_.dpiScale());
    if (!fonts_.build()) {
        error_ = "could not build the interface fonts";
        return false;
    }
    const auto texture = renderer_.uploadFontAtlas(fonts_);
    fonts_.releasePixels();
    ui_.setFontAtlas(&fonts_);
    ui_.draw().setDefaultTexture(texture);
    ui_.draw().setWhitePixelUv(fonts_.whitePixelUv());
    ui_.overlay().setDefaultTexture(texture);
    ui_.overlay().setWhitePixelUv(fonts_.whitePixelUv());
    window_.onResize = [this](int w, int h) { renderer_.resize(w, h); };
    window_.onCloseRequested = [this] {
        if (!ctx_.kitModified) return true;
        const auto answer = acm::platform::askToSaveChanges(window_.handle(), ctx_.kit.name);
        if (answer == acm::platform::SaveChangesResult::Cancel) return false;
        if (answer == acm::platform::SaveChangesResult::Save) return kitView_.saveKit(false);
        return true;
    };

    ctx_.ui = &ui_;
    ctx_.player = &player_;
    ctx_.cache = &cache_;
    ctx_.job = &job_;
    ctx_.window = window_.handle();
    ctx_.showReport = [this](const project::ExportReport& r, const std::string& what) {
        std::string text;
        if (r.ok) {
            text = what + "\n\nWritten to:\n" + r.folder + "\n\n" + std::to_string(r.programsWritten) + " program(s), "
                 + std::to_string(r.samplesWritten) + " sample(s).";
        } else {
            text = what + " failed:\n" + r.error;
        }
        if (!r.warnings.empty()) {
            text += "\n\nWarnings:";
            for (std::size_t i = 0; i < r.warnings.size() && i < 12; ++i) text += "\n  " + r.warnings[i];
            if (r.warnings.size() > 12) text += "\n  ... and " + std::to_string(r.warnings.size() - 12) + " more";
        }
        acm::platform::messageDialog(window_.handle(), r.ok ? "Export finished" : "Export failed", text, !r.ok);
    };

    kitView_.initialise(&ctx_);
    loopView_.initialise(&ctx_);
    liveView_.initialise(&ctx_);
    randomView_.initialise(&ctx_);

    browser_.onPreview = [this](const std::string& p) { preview(p); };
    browser_.onStopPreview = [this] { player_.stop(kTagPreview); };
    browser_.onBrowseForFolder = [this] { return acm::platform::pickFolderDialog(window_.handle(), "Browse folder"); };
    browser_.onActivate = [this](const std::string& p) {
        switch (tab_) {
            case Tab::Kit: kitView_.useFile(p); break;
            case Tab::Loop: loopView_.loadLoop(p); break;
            case Tab::Live: liveView_.addLoop(p); break;
            case Tab::Random: randomView_.useFolder(p); break;
        }
    };
    const auto useSelected = [this](auto fn) {
        return [this, fn] {
            if (browser_.selected().empty()) ctx_.notify("click a file in the browser first", true);
            else fn(browser_.selected());
        };
    };
    kitView_.onUseSelected = useSelected([this](const std::string& p) { kitView_.useFile(p); });
    loopView_.onUseSelected = useSelected([this](const std::string& p) { loopView_.loadLoop(p); });
    ctx_.sendPadToLive = [this](int pad) { liveView_.addOneShot(ctx_.kit, pad); };
    liveView_.onUseSelected = useSelected([this](const std::string& p) { liveView_.addLoop(p); });
    randomView_.onOpenInKitEditor = [this](const project::Kit& kit) {
        ctx_.kit = kit;
        ctx_.kitPath.clear();
        ctx_.kitModified = true;
        tab_ = Tab::Kit;
    };

    loadSettings();
    if (browser_.folder().empty())
        browser_.navigateTo(acm::paths::musicFolder().empty() ? acm::paths::documents() : acm::paths::musicFolder());

    std::string audioError;
    if (!player_.open(&audioError)) ui_.notify("no audio output: " + audioError, theme().danger, 8.0f);
    return true;
}

void App::preview(const std::string& path) {
    auto buffer = cache_.request(path);
    if (buffer) {
        PlayOptions o;
        o.tag = kTagPreview;
        player_.play(buffer, o);
        pendingPreview_.clear();
    } else {
        player_.stop(kTagPreview);
        pendingPreview_ = path;
    }
}

int App::run() {
    using Clock = std::chrono::steady_clock;
    auto previous = Clock::now();
    while (window_.pumpEvents(input_)) {
        const auto now = Clock::now();
        const float dt = std::clamp(std::chrono::duration<float>(now - previous).count(), 0.0f, 0.1f);
        previous = now;
        frame(dt);
    }
    return 0;
}

void App::frame(float dt) {
    const Vec2 size{ static_cast<float>(window_.width()), static_cast<float>(window_.height()) };
    if (size.x < 1.0f || size.y < 1.0f) {
        ::Sleep(16);
        return;
    }

    cache_.poll([this](const std::string& path, const SamplePtr& buffer) {
        if (path == pendingPreview_) {
            pendingPreview_.clear();
            if (buffer) {
                PlayOptions o;
                o.tag = kTagPreview;
                player_.play(buffer, o);
            } else {
                std::string err;
                cache_.failed(path, &err);
                ctx_.notify(acm::pathLeaf(path) + ": " + err, true);
            }
        }
        kitView_.onDecoded(path);
    });

    std::string result;
    if (job_.collect(result) && ctx_.onJobDone) {
        auto done = std::move(ctx_.onJobDone);
        ctx_.onJobDone = nullptr;
        done();
    }

    ui_.setModalActive(job_.busy());
    ui_.beginFrame(input_, size, dt);
    const auto& t = theme();
    Rect area{ 0, 0, size.x, size.y };

    drawTopBar(area.removeFromTop(t.rowHeight + t.scaled(16.0f)));
    Rect status = area.removeFromBottom(t.smallRowHeight + t.scaled(6.0f));
    const Rect browserRect = area.removeFromLeft(t.scaled(browserWidth_));
    browser_.render(ui_, browserRect);

    switch (tab_) {
        case Tab::Kit: kitView_.render(area); break;
        case Tab::Loop: loopView_.render(area); break;
        case Tab::Live: liveView_.render(area); break;
        case Tab::Random: randomView_.render(area); break;
    }

    // Status bar.
    ui_.draw().addRectFilled(status, t.panelHeader);
    char text[200];
    std::snprintf(text, sizeof(text), "  %s   |   audio: %s %.0f Hz   |   decoded cache %s   |   Space: stop preview   Ctrl+S: save kit",
                  ctx_.kitPath.empty() ? "unsaved kit" : ctx_.kitPath.c_str(),
                  player_.running() ? "on" : "OFF", player_.sampleRate(),
                  formatBytes(cache_.memoryBytes()).c_str());
    ui_.label(status, text, t.textFaint, t.fontSmall);

    // Shortcuts.
    if (!ui_.keyboardCaptured()) {
        if (input_.ctrl && ui_.input().keyPressed(key::S)) kitView_.saveKit(input_.shift);
        if (input_.ctrl && ui_.input().keyPressed(key::O)) kitView_.openKit();
        if (ui_.input().keyPressed(key::Escape)) player_.stopAll();
    }

    drawJobOverlay();
    drawDragGhost(ui_);
    ui_.endFrame();
    window_.applyCursor(ui_.cursor());

    std::string title = "onethou - " + ctx_.kit.name + (ctx_.kitModified ? " *" : "");
    static std::string lastTitle;
    if (title != lastTitle) {
        window_.setTitle(title);
        lastTitle = title;
    }

    renderer_.beginFrame(t.background);
    renderer_.render(ui_.draw());
    renderer_.render(ui_.overlay());
    renderer_.endFrame(true);
}

void App::drawTopBar(Rect area) {
    const auto& t = theme();
    ui_.draw().addRectFilled(area, t.panelHeader);
    ui_.draw().addLine({ area.x, area.bottom() - 0.5f }, { area.right(), area.bottom() - 0.5f }, t.border);
    area = area.deflated(t.scaled(8.0f));
    ui_.label(area.removeFromLeft(t.scaled(120.0f)), "onethou", t.accent, t.fontTitle);

    struct TabDef { const char* label; Tab tab; };
    for (TabDef d : { TabDef{ "KIT BUILDER", Tab::Kit }, TabDef{ "LOOP > SONG", Tab::Loop },
                      TabDef{ "LIVE LOOPS", Tab::Live },
                      TabDef{ "KIT RANDOMIZER", Tab::Random } }) {
        Rect r = area.removeFromLeft(t.scaled(140.0f));
        area.removeFromLeft(t.smallPadding);
        if (ui_.button(ui_.id(d.label), r, d.label, Ui::ButtonStyle::Toggle, tab_ == d.tab)) tab_ = d.tab;
    }

    Rect vol = area.removeFromRight(t.scaled(160.0f));
    ui_.label(vol.removeFromLeft(t.scaled(54.0f)), "volume", t.textFaint, t.fontSmall);
    float v = player_.volume;
    if (ui_.sliderNormalised(ui_.id("volume"), vol.deflated(t.scaled(4.0f)), v, t.accent)) player_.volume = v;
    area.removeFromRight(t.padding);
    ui_.meter(area.removeFromRight(t.scaled(8.0f)), player_.meter());
}

void App::drawJobOverlay() {
    if (!job_.busy()) return;
    const auto& t = theme();
    const Vec2 size = ui_.displaySize();
    auto& o = ui_.overlay();
    o.addRectFilled({ 0, 0, size.x, size.y }, t.background.withAlpha(0.6f));
    const Rect box{ size.x * 0.5f - t.scaled(240.0f), size.y * 0.5f - t.scaled(50.0f), t.scaled(480.0f), t.scaled(100.0f) };
    o.addRectFilled(box, t.panelRaised, t.cornerRadiusLarge);
    o.addRect(box, t.accent, 1.0f, t.cornerRadiusLarge);
    Rect inner = box.deflated(t.padding * 1.5f);
    o.addTextClipped(ui_.font(t.fontUiBold), inner.removeFromTop(t.rowHeight), t.text, job_.title());
    o.addTextClipped(ui_.font(t.fontSmall), inner.removeFromTop(t.rowHeight), t.textDim, job_.status());
    Rect bar = inner.removeFromTop(t.scaled(8.0f));
    o.addRectFilled(bar, t.widgetTrack, 3.0f);
    o.addRectFilled(bar.withWidth(bar.width * std::clamp(job_.progress(), 0.0f, 1.0f)), t.accent, 3.0f);
}

void App::loadSettings() {
    std::string text;
    if (!acm::readFileText(acm::paths::settingsFile(), text)) return;
    const auto json = acm::JsonValue::parse(text);
    const std::string folder = json.getString("browserFolder");
    if (!folder.empty() && acm::directoryExists(folder)) browser_.navigateTo(folder);
    ctx_.lastExportFolder = json.getString("lastExportFolder");
    ctx_.lastKitFolder = json.getString("lastKitFolder");
    browser_.autoPlay = json.getBool("autoPlay", true);
    player_.volume = json.getFloat("volume", 0.8f);
}

void App::saveSettings() const {
    acm::JsonValue json = acm::JsonValue::object();
    json.set("browserFolder", browser_.folder());
    json.set("lastExportFolder", ctx_.lastExportFolder);
    json.set("lastKitFolder", ctx_.lastKitFolder);
    json.set("autoPlay", browser_.autoPlay);
    json.set("volume", player_.volume);
    acm::writeFileText(acm::paths::settingsFile(), json.dump(2));
}

} // namespace onethou::app
