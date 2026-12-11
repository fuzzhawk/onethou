#include "MediaDecoder.h"

#include "../core/Utf.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <atomic>
#include <cstring>
#include <vector>

namespace onethou::platform {

namespace {

std::atomic<int> startCount{ 0 };

template <typename T>
void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

std::string hresultText(HRESULT hr) {
    char text[64];
    std::snprintf(text, sizeof(text), "0x%08lX", static_cast<unsigned long>(hr));
    return text;
}

// Longer than this is almost certainly a mistake (a whole album) and would
// take hundreds of megabytes as float.
constexpr double kMaxSeconds = 20.0 * 60.0;

} // namespace

void startMediaFoundation() {
    if (startCount.fetch_add(1) == 0) ::MFStartup(MF_VERSION, MFSTARTUP_LITE);
}

void stopMediaFoundation() {
    if (startCount.fetch_sub(1) == 1) ::MFShutdown();
}

std::shared_ptr<acm::SampleBuffer> decodeWithMediaFoundation(const std::string& utf8Path,
                                                             std::string* error) {
    // Worker threads decode too, and each needs COM.
    const HRESULT com = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool ownsCom = SUCCEEDED(com);

    IMFSourceReader* reader = nullptr;
    IMFMediaType* request = nullptr;
    IMFMediaType* actual = nullptr;
    std::shared_ptr<acm::SampleBuffer> result;

    const auto fail = [&](const std::string& what, HRESULT hr) {
        if (error) *error = what + " (" + hresultText(hr) + ")";
    };

    do {
        const std::wstring wide = acm::utf8ToWide(utf8Path);
        HRESULT hr = ::MFCreateSourceReaderFromURL(wide.c_str(), nullptr, &reader);
        if (FAILED(hr)) { fail("Windows could not open this file - no codec for it?", hr); break; }

        const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        reader->SetStreamSelection(stream, TRUE);

        hr = ::MFCreateMediaType(&request);
        if (FAILED(hr)) { fail("MFCreateMediaType failed", hr); break; }
        request->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        request->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        hr = reader->SetCurrentMediaType(stream, nullptr, request);
        if (FAILED(hr)) { fail("the file has no decodable audio stream", hr); break; }

        hr = reader->GetCurrentMediaType(stream, &actual);
        if (FAILED(hr)) { fail("could not read the decoded format", hr); break; }

        UINT32 channels = 0, rate = 0, bits = 0;
        actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
        actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        actual->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
        if (channels == 0 || rate == 0 || bits != 32) {
            if (error) *error = "unexpected decoded format";
            break;
        }

        std::vector<float> interleaved;
        const std::size_t limit = static_cast<std::size_t>(kMaxSeconds * rate) * channels;
        bool tooLong = false;

        for (;;) {
            DWORD flags = 0;
            IMFSample* sample = nullptr;
            hr = reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &sample);
            if (FAILED(hr)) break;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { release(sample); break; }
            if (!sample) continue;

            IMFMediaBuffer* buffer = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer))) {
                BYTE* data = nullptr;
                DWORD length = 0;
                if (SUCCEEDED(buffer->Lock(&data, nullptr, &length))) {
                    const std::size_t count = length / sizeof(float);
                    const std::size_t old = interleaved.size();
                    interleaved.resize(old + count);
                    std::memcpy(interleaved.data() + old, data, count * sizeof(float));
                    buffer->Unlock();
                }
                release(buffer);
            }
            release(sample);
            if (interleaved.size() > limit) { tooLong = true; break; }
        }

        if (tooLong) {
            if (error) *error = "file is longer than 20 minutes";
            break;
        }
        const std::int64_t frames = static_cast<std::int64_t>(interleaved.size() / channels);
        if (frames <= 0) {
            if (error) *error = "the file decoded to no audio";
            break;
        }

        // Keep at most two channels: the MPC is stereo at most anyway.
        const int outChannels = channels >= 2 ? 2 : 1;
        result = std::make_shared<acm::SampleBuffer>(outChannels, frames, static_cast<double>(rate));
        for (int c = 0; c < outChannels; ++c) {
            float* dst = result->channelForWrite(c);
            for (std::int64_t i = 0; i < frames; ++i)
                dst[i] = interleaved[static_cast<std::size_t>(i) * channels + static_cast<std::size_t>(c)];
        }
    } while (false);

    release(actual);
    release(request);
    release(reader);
    if (ownsCom) ::CoUninitialize();
    return result;
}

} // namespace onethou::platform
