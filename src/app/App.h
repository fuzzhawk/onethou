// The application: window, renderer, audio, and the three tabs.
#pragma once

#include "../gfx/FontAtlas.h"
#include "../gfx/Renderer.h"
#include "../platform/Window.h"
#include "Browser.h"
#include "Context.h"
#include "KitView.h"
#include "LoopView.h"
#include "LiveLoopView.h"
#include "RandomView.h"

#include <string>

namespace onethou::app {

class App {
public:
    App();
    ~App();
    bool initialise();
    int run();
    const std::string& errorText() const { return error_; }

private:
    enum class Tab { Kit, Loop, Live, Random };

    void frame(float dt);
    void drawTopBar(Rect area);
    void drawJobOverlay();
    void preview(const std::string& path);
    void loadSettings();
    void saveSettings() const;

    std::string error_;
    acm::platform::Window window_;
    acm::gfx::Renderer renderer_;
    acm::gfx::FontAtlas fonts_;
    Ui ui_;
    acm::ui::InputState input_;

    Player player_;
    DecodeCache cache_;
    Job job_;
    Context ctx_;

    Browser browser_;
    KitView kitView_;
    LoopView loopView_;
    LiveLoopView liveView_;
    RandomView randomView_;
    Tab tab_ = Tab::Kit;
    std::string pendingPreview_;
    float browserWidth_ = 330.0f;
};

} // namespace onethou::app
