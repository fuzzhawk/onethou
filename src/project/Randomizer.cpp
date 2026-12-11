#include "Randomizer.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <random>

namespace onethou::project {

namespace {

void collect(const std::string& folder, bool recursive, std::vector<std::string>& out, int depth) {
    if (depth > 12) return;   // symlink loops, junctions
    for (const auto& e : acm::listDirectory(folder)) {
        if (e.name.empty() || e.name[0] == '.') continue;
        if (e.isDirectory) {
            if (recursive) collect(e.fullPath, true, out, depth + 1);
        } else if (audio::isAudioFile(e.fullPath)) {
            out.push_back(e.fullPath);
        }
    }
}

} // namespace

std::vector<std::string> collectAudioFiles(const std::string& folder, bool recursive) {
    std::vector<std::string> files;
    if (!folder.empty()) collect(folder, recursive, files, 0);
    std::sort(files.begin(), files.end());
    return files;
}

std::vector<Kit> generateRandomKits(const RandomizerSettings& settings, std::string* error) {
    std::vector<Kit> kits;
    const int count = std::clamp(settings.programCount, 1, 999);

    std::uint32_t seed = settings.seed;
    if (seed == 0)
        seed = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    std::mt19937 rng(seed);

    // A shuffled deck per pad; folders shared by several pads share a file list
    // but each pad keeps its own deck.
    std::map<std::string, std::vector<std::string>> fileCache;
    std::array<std::vector<std::string>, mpc::kPads> decks;
    std::array<std::vector<std::string>, mpc::kPads> pools;
    int configured = 0;

    for (int p = 0; p < mpc::kPads; ++p) {
        const auto& src = settings.pads[static_cast<std::size_t>(p)];
        if (src.folder.empty()) continue;
        const std::string key = src.folder + (src.recursive ? "|r" : "|f");
        auto it = fileCache.find(key);
        if (it == fileCache.end())
            it = fileCache.emplace(key, collectAudioFiles(src.folder, src.recursive)).first;
        pools[static_cast<std::size_t>(p)] = it->second;
        if (it->second.empty()) {
            if (error) *error = mpc::padLabel(p) + ": no audio files in " + src.folder;
            return {};
        }
        ++configured;
    }
    if (configured == 0) {
        if (error) *error = "choose a folder for at least one pad";
        return {};
    }

    const std::string prefix = mpc::sanitiseName(settings.namePrefix.empty() ? "RANDOM" : settings.namePrefix, 12);
    for (int k = 0; k < count; ++k) {
        Kit kit = settings.templateKit;
        kit.defaultRender = settings.render;
        char number[8];
        std::snprintf(number, sizeof(number), "%03d", k + 1);
        kit.name = prefix.substr(0, mpc::kMaxNameLength - 3) + number;

        for (int p = 0; p < mpc::kPads; ++p) {
            auto& pool = pools[static_cast<std::size_t>(p)];
            if (pool.empty()) {
                if (!settings.keepTemplateSamples) kit.clearPad(p);
                continue;
            }
            auto& deck = decks[static_cast<std::size_t>(p)];
            if (deck.empty()) {
                deck = pool;
                std::shuffle(deck.begin(), deck.end(), rng);
            }
            const std::string file = deck.back();
            deck.pop_back();

            // The template's per-layer tuning, level and range stay; only the
            // first layer's sound changes, and the other layers are cleared so
            // a random kick is not stacked on the template's kick.
            auto& pad = kit.program.pads[static_cast<std::size_t>(p)];
            const auto keepLayer = pad.layers[0];
            kit.clearPad(p);
            pad.layers[0] = keepLayer;
            kit.assign(p, file, 0);
            kit.sources[static_cast<std::size_t>(p)][0].render = settings.render;
        }
        kits.push_back(std::move(kit));
    }
    return kits;
}

ExportReport exportRandomKits(const RandomizerSettings& settings, const std::string& folder,
                              const ProgressFn& progress) {
    ExportReport report;
    report.folder = folder;

    std::string error;
    const auto kits = generateRandomKits(settings, &error);
    if (kits.empty()) {
        report.error = error;
        return report;
    }
    if (!acm::createDirectories(folder)) {
        report.error = "could not create " + folder;
        return report;
    }

    SampleWriter writer;
    writer.folder = folder;
    writer.report = &report;
    std::vector<std::string> programNames;

    for (std::size_t k = 0; k < kits.size(); ++k) {
        const Kit& kit = kits[k];
        mpc::Program program = kit.program;
        for (int p = 0; p < mpc::kPads; ++p)
            for (int l = 0; l < mpc::kLayers; ++l) {
                const auto& src = kit.sources[static_cast<std::size_t>(p)][static_cast<std::size_t>(l)];
                auto& layer = program.pads[static_cast<std::size_t>(p)].layers[static_cast<std::size_t>(l)];
                if (src.empty()) { layer.name.clear(); continue; }
                if (progress)
                    progress(static_cast<float>(k) / static_cast<float>(kits.size()),
                             kit.name + "  " + mpc::padLabel(p) + "  " + acm::pathLeaf(src.path));
                layer.name = writer.write(src.path, src.render, src.mpcName);
            }

        const std::string name = mpc::uniqueName(kit.name, programNames);
        const auto bytes = mpc::writeProgram(program);
        std::string err;
        if (!acm::writeFileBytes(acm::pathJoin(folder, name + ".PGM"), bytes.data(), bytes.size(), &err))
            report.warnings.push_back(name + ".PGM: " + err);
        else
            ++report.programsWritten;
    }

    report.ok = report.programsWritten > 0;
    if (!report.ok && report.error.empty()) report.error = "no programs could be written";
    if (progress) progress(1.0f, "done");
    return report;
}

} // namespace onethou::project
