#include "Player.h"

#include <algorithm>
#include <cmath>

namespace onethou::app {

// -- Player -------------------------------------------------------------------

Player::Player() = default;

Player::~Player() { close(); }

bool Player::open(std::string* error) {
    close();
    device_ = acm::platform::createAudioDevice(acm::platform::AudioBackend::Wasapi);
    if (!device_) {
        if (error) *error = "no audio backend";
        return false;
    }
    acm::platform::AudioDeviceSettings settings;
    settings.backend = acm::platform::AudioBackend::Wasapi;
    settings.enableInput = false;
    settings.blockSize = 256;
    const bool ok = device_->open(settings, [this](const float*, int, float* out, int channels, int frames) {
        render(out, channels, frames);
    });
    if (!ok) {
        if (error) *error = device_->status().error;
        return false;
    }
    deviceRate_ = device_->status().sampleRate > 0.0 ? device_->status().sampleRate : 48000.0;
    return true;
}

void Player::close() {
    if (device_) {
        device_->close();
        device_.reset();
    }
}

bool Player::running() const { return device_ && device_->running(); }

void Player::play(const SamplePtr& buffer, const PlayOptions& o) {
    if (!buffer || buffer->empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    addVoice(buffer, o);
}

void Player::playTogether(const std::vector<std::pair<SamplePtr, PlayOptions>>& voices) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [buffer, o] : voices)
        if (buffer && !buffer->empty()) addVoice(buffer, o);
}

void Player::setGain(int tag, float gain) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : voices_)
        if (v.options.tag == tag) v.options.gain = gain;
}

void Player::addVoice(const SamplePtr& buffer, const PlayOptions& o) {
    for (auto& v : voices_) {
        const bool sameTag = o.exclusive && v.options.tag == o.tag;
        const bool choked = std::find(o.choke.begin(), o.choke.end(), v.options.tag) != o.choke.end();
        if (sameTag || choked) v.stopping = true;
    }

    Voice v;
    v.buffer = buffer;
    v.options = o;
    v.end = o.end > 0 ? std::min(o.end, buffer->frames()) : buffer->frames();
    v.options.start = std::clamp<std::int64_t>(o.start, 0, std::max<std::int64_t>(0, v.end - 1));
    v.position = o.reverse ? static_cast<double>(v.end - 1) : static_cast<double>(v.options.start);
    v.step = buffer->sampleRate() / deviceRate_ * std::pow(2.0, o.cents / 1200.0);
    v.gainNow = o.gain;
    v.serial = ++serial_;
    voices_.push_back(std::move(v));
}

void Player::stop(int tag) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : voices_)
        if (v.options.tag == tag) v.stopping = true;
}

void Player::stopAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : voices_) v.stopping = true;
}

bool Player::playing(int tag) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& v : voices_)
        if (v.options.tag == tag && !v.stopping) return true;
    return false;
}

std::int64_t Player::position(int tag) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::int64_t pos = -1;
    std::uint64_t newest = 0;
    for (const auto& v : voices_)
        if (v.options.tag == tag && !v.stopping && v.serial > newest) {
            newest = v.serial;
            pos = static_cast<std::int64_t>(v.position);
        }
    return pos;
}

void Player::render(float* out, int channels, int frames) {
    std::fill(out, out + static_cast<std::size_t>(channels) * static_cast<std::size_t>(frames), 0.0f);

    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) return;

    const float master = std::clamp(volume, 0.0f, 1.5f);
    const float releaseStep = 1.0f / (0.005f * static_cast<float>(deviceRate_));   // 5 ms
    const float gainStep = 1.0f / (0.010f * static_cast<float>(deviceRate_));      // 10 ms
    float peak = 0.0f;

    for (auto& v : voices_) {
        const auto& b = *v.buffer;
        const auto& o = v.options;
        const float panL = o.pan <= 0.0f ? 1.0f : 1.0f - o.pan;
        const float panR = o.pan >= 0.0f ? 1.0f : 1.0f + o.pan;
        const double start = static_cast<double>(o.start);
        const double end = static_cast<double>(v.end);
        const double length = end - start;
        const float fadeInFrames = o.fadeInMs * 0.001f * static_cast<float>(b.sampleRate());
        const float fadeOutFrames = o.fadeOutMs * 0.001f * static_cast<float>(b.sampleRate());

        for (int i = 0; i < frames; ++i) {
            if (v.stopping) {
                v.fade -= releaseStep;
                if (v.fade <= 0.0f) { v.fade = 0.0f; break; }
            }
            const bool past = o.reverse ? v.position < start : v.position >= end - 1;
            if (past) {
                if (o.loop && length > 1.0) {
                    v.position = o.reverse ? end - 1.0 : start + std::fmod(v.position - start, length);
                } else {
                    v.stopping = true;
                    v.fade = 0.0f;
                    break;
                }
            }

            const auto idx = static_cast<std::int64_t>(v.position);
            const float frac = static_cast<float>(v.position - static_cast<double>(idx));
            if (v.gainNow != o.gain)
                v.gainNow = v.gainNow < o.gain ? std::min(o.gain, v.gainNow + gainStep)
                                               : std::max(o.gain, v.gainNow - gainStep);
            float gain = v.gainNow * v.fade * master;
            if (fadeInFrames > 0.0f) {
                const double into = o.reverse ? end - v.position : v.position - start;
                if (into < fadeInFrames) gain *= static_cast<float>(into) / fadeInFrames;
            }
            if (fadeOutFrames > 0.0f) {
                const double left = o.reverse ? v.position - start : end - v.position;
                if (left < fadeOutFrames) gain *= static_cast<float>(left) / fadeOutFrames;
            }

            const auto sample = [&](int c) {
                const float* d = b.channelWrapped(c);
                const float a = d[idx];
                const float n = idx + 1 < b.frames() ? d[idx + 1] : a;
                return a + (n - a) * frac;
            };
            const float l = sample(0) * gain * panL;
            const float r = sample(1) * gain * panR;
            float* frame = out + static_cast<std::size_t>(i) * static_cast<std::size_t>(channels);
            frame[0] += l;
            if (channels > 1) frame[1] += r;

            v.position += o.reverse ? -v.step : v.step;
        }
    }

    voices_.erase(std::remove_if(voices_.begin(), voices_.end(),
                                 [](const Voice& v) { return v.stopping && v.fade <= 0.0f; }),
                  voices_.end());

    for (int i = 0; i < frames * channels; ++i) {
        // Soft safety clip: previews of a dozen stacked pads should not crack.
        float& s = out[i];
        if (s > 1.0f || s < -1.0f) s = std::tanh(s);
        peak = std::max(peak, std::abs(s));
    }
    meter_.store(std::max(peak, meter_.load() * 0.9f));
}

// -- DecodeCache ---------------------------------------------------------------

namespace {
constexpr std::size_t kCacheLimit = 768u * 1024u * 1024u;
}

DecodeCache::DecodeCache() : thread_([this] { worker(); }) {}

DecodeCache::~DecodeCache() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

SamplePtr DecodeCache::get(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = ready_.find(path); it != ready_.end()) {
        recent_.remove(path);
        recent_.push_front(path);
        return it->second;
    }
    if (errors_.count(path)) return nullptr;
    if (std::find(queue_.begin(), queue_.end(), path) == queue_.end()) {
        queue_.push_back(path);
        wake_.notify_one();
    }
    return nullptr;
}

SamplePtr DecodeCache::request(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = ready_.find(path); it != ready_.end()) {
        recent_.remove(path);
        recent_.push_front(path);
        return it->second;
    }
    errors_.erase(path);   // try again: the file may have been fixed
    queue_.erase(std::remove(queue_.begin(), queue_.end(), path), queue_.end());
    queue_.push_front(path);
    wake_.notify_one();
    return nullptr;
}

bool DecodeCache::failed(const std::string& path, std::string* error) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = errors_.find(path);
    if (it == errors_.end()) return false;
    if (error) *error = it->second;
    return true;
}

bool DecodeCache::pending(const std::string& path) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::find(queue_.begin(), queue_.end(), path) != queue_.end();
}

void DecodeCache::forget(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = ready_.find(path); it != ready_.end()) {
        bytes_ -= it->second->memoryBytes();
        ready_.erase(it);
    }
    errors_.erase(path);
    recent_.remove(path);
}

void DecodeCache::poll(const std::function<void(const std::string&, const SamplePtr&)>& onReady) {
    std::vector<std::string> finished;
    std::vector<SamplePtr> buffers;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        finished.swap(finished_);
        for (const auto& p : finished) {
            auto it = ready_.find(p);
            buffers.push_back(it != ready_.end() ? it->second : nullptr);
        }
    }
    for (std::size_t i = 0; i < finished.size(); ++i) onReady(finished[i], buffers[i]);
}

std::size_t DecodeCache::memoryBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return bytes_;
}

void DecodeCache::evict() {
    while (bytes_ > kCacheLimit && recent_.size() > 1) {
        const std::string victim = recent_.back();
        recent_.pop_back();
        if (auto it = ready_.find(victim); it != ready_.end()) {
            bytes_ -= it->second->memoryBytes();
            ready_.erase(it);
        }
    }
}

void DecodeCache::worker() {
    audio::initialiseDecoders();
    for (;;) {
        std::string path;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return quit_ || !queue_.empty(); });
            if (quit_) break;
            path = queue_.front();
            queue_.pop_front();
            if (ready_.count(path)) continue;
        }

        std::string error;
        SamplePtr buffer = audio::loadAudio(path, &error);

        std::lock_guard<std::mutex> lock(mutex_);
        if (buffer) {
            ready_[path] = buffer;
            bytes_ += buffer->memoryBytes();
            recent_.remove(path);
            recent_.push_front(path);
            evict();
        } else {
            errors_[path] = error.empty() ? "could not decode" : error;
        }
        finished_.push_back(path);
    }
    audio::shutdownDecoders();
}

// -- Job -------------------------------------------------------------------------

Job::~Job() {
    if (thread_.joinable()) thread_.join();
}

void Job::start(std::string title,
                std::function<std::string(const std::function<void(float, const std::string&)>&)> work) {
    if (running_.load()) return;
    if (thread_.joinable()) thread_.join();
    title_ = std::move(title);
    progress_.store(0.0f);
    finished_.store(false);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.clear();
        result_.clear();
    }
    running_.store(true);
    thread_ = std::thread([this, work = std::move(work)] {
        audio::initialiseDecoders();
        const auto report = [this](float p, const std::string& s) {
            progress_.store(p);
            std::lock_guard<std::mutex> lock(mutex_);
            status_ = s;
        };
        std::string result = work(report);
        audio::shutdownDecoders();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            result_ = std::move(result);
        }
        finished_.store(true);
        running_.store(false);
    });
}

std::string Job::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

bool Job::collect(std::string& outResult) {
    if (!finished_.exchange(false)) return false;
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    outResult = result_;
    return true;
}

} // namespace onethou::app
