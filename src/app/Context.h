// What every view shares: the UI, audio, decoding, the background job, and
// the document being edited.
#pragma once

#include "../project/Kit.h"
#include "Player.h"
#include "Widgets.h"

#include <functional>
#include <string>

namespace onethou::app {

struct Context {
    Ui* ui = nullptr;
    Player* player = nullptr;
    DecodeCache* cache = nullptr;
    Job* job = nullptr;
    void* window = nullptr;           // HWND for dialogs

    project::Kit kit;
    std::string kitPath;              // empty until saved
    bool kitModified = false;

    // Remembered between runs.
    std::string lastExportFolder;
    std::string lastKitFolder;

    // Shown at the end of a job: what it wrote and anything that went wrong.
    std::function<void(const project::ExportReport&, const std::string& what)> showReport;

    // Copies a kit pad (samples and settings) into the live loops set.
    std::function<void(int pad)> sendPadToLive;

    // Run once on the UI thread when the current background job finishes.
    std::function<void()> onJobDone;

    void notify(const std::string& text, bool error = false);
};

} // namespace onethou::app
