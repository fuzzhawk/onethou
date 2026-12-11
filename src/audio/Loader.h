// One entry point for every audio file the app can open.
//
// WAV and AIFF go through acomposter's own decoders (exact, fast, keep loop
// and tempo metadata). Everything else - MP3, M4A/AAC, FLAC, WMA, and OGG
// where the Windows codec is installed - is decoded by Windows Media
// Foundation, which ships with Windows 10, so no third-party codec is bundled.
#pragma once

#include "SampleBuffer.h"

#include <memory>
#include <string>
#include <vector>

namespace onethou::audio {

using SamplePtr = std::shared_ptr<const acm::SampleBuffer>;

SamplePtr loadAudio(const std::string& utf8Path, std::string* error = nullptr);

// Lowercase, dot-prefixed extensions the browser lists.
const std::vector<std::string>& browsableExtensions();
bool isAudioFile(const std::string& utf8Path);

// Call once per process (and once per thread that decodes) on Windows.
void initialiseDecoders();
void shutdownDecoders();

} // namespace onethou::audio
