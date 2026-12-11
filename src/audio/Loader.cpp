#include "Loader.h"

#include "AudioFile.h"
#include "../core/FileIo.h"

#include <algorithm>

#ifdef _WIN32
#include "../platform/MediaDecoder.h"
#endif

namespace onethou::audio {

const std::vector<std::string>& browsableExtensions() {
    static const std::vector<std::string> list = {
        ".wav", ".wave", ".aif", ".aiff", ".aifc",
#ifdef _WIN32
        ".mp3", ".m4a", ".aac", ".mp4", ".flac", ".wma", ".ogg", ".opus", ".snd",
#endif
    };
    return list;
}

bool isAudioFile(const std::string& utf8Path) {
    const std::string ext = acm::pathExtension(utf8Path);
    const auto& list = browsableExtensions();
    return std::find(list.begin(), list.end(), ext) != list.end();
}

SamplePtr loadAudio(const std::string& utf8Path, std::string* error) {
    acm::audiofile::LoadOptions options;
    options.buildOverview = true;
    options.overviewBuckets = 1024;

    if (acm::audiofile::isSupportedFile(utf8Path)) {
        auto buffer = acm::audiofile::load(utf8Path, error, options);
        if (buffer) {
            buffer->sourcePath = utf8Path;
            return buffer;
        }
        // A .wav that our decoder cannot read (ADPCM, say) may still be
        // something Media Foundation can decode.
    }

#ifdef _WIN32
    auto buffer = platform::decodeWithMediaFoundation(utf8Path, error);
    if (buffer) {
        buffer->sourcePath = utf8Path;
        buffer->displayName = acm::pathStem(utf8Path);
        buffer->detectedBpm = acm::audiofile::guessBpmFromName(acm::pathLeaf(utf8Path));
        buffer->buildOverview(options.overviewBuckets);
        buffer->computePeak();
    }
    return buffer;
#else
    if (error && error->empty()) *error = "unsupported format on this platform";
    return nullptr;
#endif
}

void initialiseDecoders() {
#ifdef _WIN32
    platform::startMediaFoundation();
#endif
}

void shutdownDecoders() {
#ifdef _WIN32
    platform::stopMediaFoundation();
#endif
}

} // namespace onethou::audio
