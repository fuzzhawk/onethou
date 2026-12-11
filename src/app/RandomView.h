// The randomizer tab: a folder per pad, N programs out.
#pragma once

#include "../project/Randomizer.h"
#include "Context.h"

#include <map>
#include <string>
#include <vector>

namespace onethou::app {

class RandomView {
public:
    void initialise(Context* context) { ctx_ = context; }
    void render(const Rect& bounds);
    void exportPrograms();

    // Double-click on a browser folder/file: set the selected row's folder.
    void useFolder(const std::string& path);

    // Loads one of the previewed kits into the Kit tab.
    std::function<void(const project::Kit&)> onOpenInKitEditor;

private:
    int fileCount(const std::string& folder, bool recursive);
    void roll();

    Context* ctx_ = nullptr;
    project::RandomizerSettings settings_;
    bool useKitAsTemplate_ = true;
    int bank_ = 0;
    int selectedRow_ = 0;
    int seed_ = 0;
    std::map<std::string, int> counts_;
    std::vector<project::Kit> rolled_;
    int rolledSelected_ = -1;
    std::string rollError_;
};

} // namespace onethou::app
