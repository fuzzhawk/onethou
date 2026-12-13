// Audio playback: previews from the browser, pads, and the loop.
//
// A handful of voices mixed into the WASAPI output. The UI thread edits the
// voice list under a mutex; the audio thread only ever try_locks it, so a UI
// stall can at worst cost one block of silence, never a glitch-inducing wait.
//
// Decoding is not done here. Files are decoded by the DecodeCache on a worker
// thread, and only finished buffers reach the player.
#pragma once

#include "../audio/Loader.h"
#include "../platform/AudioDevice.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace onethou::app {

using audio::SamplePtr;

// Voice tags: who started a voice, so it can be stopped or followed.
inline constexpr int kTagPreview = 1000;   // the browser
inline constexpr int kTagLoop = 1001;      // the loop view
inline constexpr int kTagLive = 1100;      // live loops: 1100 + loop index
// Pads use their pad index (0..63).

struct PlayOptions {
    int tag = kTagPreview;
    float gain = 1.0f;           // linear
    float pan = 0.0f;            // -1..1
    double cents = 0.0;          // pitch, as the MPC's tune does it (by speed)
    std::int64_t start = 0;      // frames
    std::int64_t end = 0;        // 0 = to the end
    bool loop = false;
    // Stops other voices with this tag first (mono / previews).
    bool exclusive = true;
    // Stops voices of these tags (an MPC mute group).
    std::vector<int> choke;
    float fadeInMs = 0.0f;
    float fadeOutMs = 0.0f;
    bool reverse = false;
};

class Player {
public:
    Player();
    ~Player();

    bool open(std::string* error);
    void close();
    bool running() const;
    double sampleRate() const { return deviceRate_; }

    void play(const SamplePtr& buffer, const PlayOptions& options);
    // Starts several voices on the same sample frame (the live-loop mix).
    void playTogether(const std::vector<std::pair<SamplePtr, PlayOptions>>& voices);
    void stop(int tag);
    // Changes the gain of every voice with `tag`, smoothly (no click).
    void setGain(int tag, float gain);
    void stopAll();
    bool playing(int tag) const;
    // Playback position of the newest voice with `tag`, in source frames, or -1.
    std::int64_t position(int tag) const;

    float volume = 0.8f;       // master, linear; written by the UI, read by audio
    float meter() const { return meter_.load(); }

private:
    struct Voice {
        SamplePtr buffer;
        PlayOptions options;
        double position = 0.0;
        double step = 1.0;
        std::int64_t end = 0;
        float fade = 1.0f;          // release fade on stop
        float gainNow = 1.0f;       // follows options.gain over ~10 ms
        bool stopping = false;
        std::uint64_t serial = 0;
    };

    void render(float* output, int channels, int frames);
    void addVoice(const SamplePtr& buffer, const PlayOptions& options);   // mutex held

    std::unique_ptr<acm::platform::AudioDevice> device_;
    double deviceRate_ = 48000.0;

    mutable std::mutex mutex_;
    std::vector<Voice> voices_;
    std::uint64_t serial_ = 0;
    std::atomic<float> meter_{ 0.0f };
};

// Background decoding with a small cache, so a click in the browser starts
// playing as soon as the file is decoded without freezing the window.
class DecodeCache {
public:
    DecodeCache();
    ~DecodeCache();

    // Returns the buffer if it is ready. Otherwise queues it (once) and
    // returns null; ready() turns true once it is done.
    SamplePtr get(const std::string& path);
    // Same, but jumps the queue: the user is waiting for this one.
    SamplePtr request(const std::string& path);
    bool failed(const std::string& path, std::string* error = nullptr) const;
    bool pending(const std::string& path) const;
    void forget(const std::string& path);

    // Called on the UI thread for each file finished since the last call.
    void poll(const std::function<void(const std::string& path, const SamplePtr&)>& onReady);

    std::size_t memoryBytes() const;

private:
    void worker();
    void evict();

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::string> queue_;
    std::unordered_map<std::string, SamplePtr> ready_;
    std::unordered_map<std::string, std::string> errors_;
    std::list<std::string> recent_;          // most recent first
    std::vector<std::string> finished_;
    std::size_t bytes_ = 0;
    bool quit_ = false;
    std::thread thread_;
};

// One background job at a time (exports, loop analysis): progress and status
// for the UI, a result when it is done.
class Job {
public:
    ~Job();
    bool busy() const { return running_.load(); }
    // Starts `work` on a thread. `work` reports through the setter it is given.
    void start(std::string title,
               std::function<std::string(const std::function<void(float, const std::string&)>&)> work);
    float progress() const { return progress_.load(); }
    std::string status() const;
    const std::string& title() const { return title_; }
    // True once, on the UI thread, when the job has finished; `outResult` is
    // what `work` returned.
    bool collect(std::string& outResult);

private:
    std::thread thread_;
    std::atomic<bool> running_{ false };
    std::atomic<bool> finished_{ false };
    std::atomic<float> progress_{ 0.0f };
    mutable std::mutex mutex_;
    std::string status_;
    std::string result_;
    std::string title_;
};

} // namespace onethou::app
