// The audio file browser down the left of the window.
//
// One click previews a file; arrow keys step through a folder auditioning as
// they go; typing in the search box searches the current folder and every
// folder under it, on a background thread so a big sample library does not
// freeze the window. Files (and folders, for the randomizer) are dragged from
// here onto pads, the loop view, or randomizer rows.
#pragma once

#include "../core/FileIo.h"
#include "Widgets.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace onethou::app {

class Browser {
public:
    Browser();
    ~Browser();

    void navigateTo(const std::string& folder);
    const std::string& folder() const { return folder_; }

    void render(Ui& ui, const Rect& bounds);

    // Called when a file should be auditioned (click, arrow keys).
    std::function<void(const std::string& path)> onPreview;
    std::function<void()> onStopPreview;
    // Double-click: "use this", which the active tab interprets.
    std::function<void(const std::string& path)> onActivate;
    std::function<std::string()> onBrowseForFolder;

    bool autoPlay = true;
    // The file most recently selected, for the views' "use selected" buttons.
    const std::string& selected() const { return selected_; }

private:
    struct Entry {
        std::string name;
        std::string path;
        std::string detail;    // relative folder in search results
        bool isDirectory = false;
        std::int64_t size = 0;
    };

    void refresh();
    void startSearch();
    void stopSearch();
    void select(int index, bool preview);
    const std::vector<Entry>& visible() const;

    std::string folder_;
    std::vector<Entry> entries_;
    std::string selected_;
    int selectedIndex_ = -1;
    std::string query_;
    std::string pathEdit_;

    // Search.
    std::thread searchThread_;
    std::atomic<bool> searchCancel_{ false };
    std::atomic<bool> searching_{ false };
    mutable std::mutex searchMutex_;
    std::vector<Entry> results_;
    std::vector<Entry> resultsSnapshot_;
    std::atomic<int> scanned_{ 0 };
    std::string searchedFor_;
    bool scrollToSelection_ = false;
};

} // namespace onethou::app
