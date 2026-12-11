// Decoding through Windows Media Foundation (MP3, AAC/M4A, FLAC, WMA, ...).
#pragma once

#include "../audio/SampleBuffer.h"

#include <memory>
#include <string>

namespace onethou::platform {

void startMediaFoundation();
void stopMediaFoundation();

// Decodes the whole file to float at its native rate and channel count.
std::shared_ptr<acm::SampleBuffer> decodeWithMediaFoundation(const std::string& utf8Path,
                                                             std::string* error);

} // namespace onethou::platform
