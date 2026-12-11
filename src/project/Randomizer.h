// Kit randomizer: a folder of sounds per pad, N programs out.
//
// Each configured pad draws a random file from its folder for every program.
// Draws come from a shuffled deck per pad, so no file repeats on a pad until
// the folder has been used up. All programs share one output folder and one
// set of WAVs, written once each however many programs use them - which is
// also what the MPC needs, since it looks for a program's samples beside it.
#pragma once

#include "Kit.h"

#include <cstdint>
#include <string>
#include <vector>

namespace onethou::project {

struct RandomPadSource {
    std::string folder;        // empty = pad not randomised
    bool recursive = true;
};

struct RandomizerSettings {
    std::array<RandomPadSource, mpc::kPads> pads;
    int programCount = 10;
    std::string namePrefix = "RANDOM";
    std::uint32_t seed = 0;     // 0 = pick one from the clock

    // Pad settings (mute groups, filters, levels...) for every program come
    // from this kit, so a randomised kit can still have its hats choked.
    Kit templateKit;
    // Pads the template already fills and no folder is set for keep their
    // sample in every program.
    bool keepTemplateSamples = true;

    dsp::RenderSettings render;
};

// The audio files a pad would draw from, sorted by path.
std::vector<std::string> collectAudioFiles(const std::string& folder, bool recursive);

// Builds the kits without writing anything, for a preview list.
std::vector<Kit> generateRandomKits(const RandomizerSettings& settings, std::string* error = nullptr);

ExportReport exportRandomKits(const RandomizerSettings& settings, const std::string& folder,
                              const ProgressFn& progress = {});

} // namespace onethou::project
