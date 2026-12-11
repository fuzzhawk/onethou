// The loop tab: song-mode export.
//
// Load a loop, check the detected tempo and bar count (or type them), choose
// whole-loop or chopped, listen to it exactly as it will be written, and export
// a folder the MPC plays with one press of PLAY.
#pragma once

#include "../project/LoopExport.h"
#include "Context.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace onethou::app {

class LoopView {
public:
    ~LoopView();
    void initialise(Context* context) { ctx_ = context; }
    void render(const Rect& bounds);

    void loadLoop(const std::string& path);
    void exportLoop();

    std::function<void()> onUseSelected;

private:
    void startAnalysis();
    void startPreview();
    void join();
    std::string previewKey() const;
    void playSlice(int index);

    Context* ctx_ = nullptr;
    project::LoopExportSettings settings_;
    int sensitivity_ = 50;

    // Background work: tempo analysis on load, then the rendered preview.
    std::thread worker_;
    std::atomic<bool> working_{ false };
    std::mutex mutex_;
    bool analysisReady_ = false;
    dsp::TempoEstimate estimate_;
    std::shared_ptr<project::LoopPreview> preview_;
    std::shared_ptr<project::LoopPreview> incoming_;
    std::string builtKey_;
    std::string wantedKey_;
    float idleSeconds_ = 0.0f;
    bool haveEstimate_ = false;
    bool pendingAnalysis_ = false;
    std::string analysisError_;
};

} // namespace onethou::app
