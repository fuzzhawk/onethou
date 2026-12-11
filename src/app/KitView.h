// The kit tab: sixty-four pads in four banks, four layers each, every program
// setting the MPC1000 stores, and export to an MPC-ready folder.
#pragma once

#include "Context.h"

#include <functional>
#include <string>
#include <unordered_map>

namespace onethou::app {

class KitView {
public:
    void initialise(Context* context) { ctx_ = context; }
    void render(const Rect& bounds);

    // A file chosen in the browser by double-click: onto the selected pad.
    void useFile(const std::string& path);
    // Decoded audio arrived; a pad press may have been waiting for it.
    void onDecoded(const std::string& path);

    void newKit();
    void openKit();
    bool saveKit(bool saveAs);
    void exportKit();

    int selectedPad() const { return pad_; }
    void playPad(int pad, int velocity = 127);

    // "Use selected": put the browser's selected file on the current layer.
    std::function<void()> onUseSelected;

private:
    void drawToolbar(Rect area);
    void drawPads(Rect area);
    void drawEditor(Rect area);
    void drawLayer(Form& form, int pad, int layer);
    void drawPadSettings(Form& form, int pad);
    void drawProgramSettings(Form& form);
    void assignFolder(int startPad, const std::string& folder);
    float normaliseGain(const project::LayerSource& src, const acm::SampleBuffer& buffer);
    void modified() { ctx_->kitModified = true; }

    Context* ctx_ = nullptr;
    int bank_ = 0;
    int pad_ = 0;
    int layer_ = 0;
    int pendingPad_ = -1;
    int seqBase_ = 0;
    float flash_[64] = {};
    std::unordered_map<std::string, float> peakCache_;
};

} // namespace onethou::app
