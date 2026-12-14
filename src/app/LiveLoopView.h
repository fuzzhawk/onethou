// The live loops tab: up to 16 loops, each on its own pad and sequencer
// track, exported as one program and one looping sequence. On the MPC, TRACK
// MUTE turns pads 1-16 into on/off switches for the loops while it plays.
//
// The tab has its own little mixer that does the same thing, so sections can
// be tried out before anything is copied to the card.
#pragma once

#include "../project/MultiLoop.h"
#include "Context.h"

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace onethou::app {

class LiveLoopView {
public:
    ~LiveLoopView();
    void initialise(Context* context) { ctx_ = context; }
    void render(const Rect& bounds);

    void addLoop(const std::string& path);
    // Copies pad `pad` of `kit` in as a finger-drumming one-shot.
    void addOneShot(const project::Kit& kit, int pad);
    void exportLoops();

    std::function<void()> onUseSelected;

private:
    void pumpWorker();
    void startMix();
    void stopMix();
    void applyMutes();
    std::string mixKey() const;
    void removeLoop(int index);
    void moveLoop(int from, int to);
    void drawPadGrid(const Rect& area);
    void drawOneShots(Rect area);
    void playOneShot(int index);

    Context* ctx_ = nullptr;
    project::LiveLoopSettings settings_;
    bool tempoFromLoop_ = true;                  // song BPM follows loop 1 until typed
    std::array<bool, project::kMaxLiveLoops> muted_{};

    // One worker: tempo analysis of new loops, then rendering the mix.
    std::thread worker_;
    std::atomic<bool> working_{ false };
    std::mutex mutex_;
    std::deque<std::string> toAnalyse_;
    struct Analysis { std::string path; double bpm = 0.0; int bars = 0; double seconds = 0.0; std::string error; };
    std::vector<Analysis> analysed_;
    std::string analysing_;
    bool wantMix_ = false;
    std::vector<audio::SamplePtr> mix_;          // rendered loops, by index
    std::string mixBuiltKey_;
    std::string playingKey_;
    bool mixReady_ = false;
    std::vector<std::string> errors_;            // per loop, from analysis
};

} // namespace onethou::app
