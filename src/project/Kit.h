// A kit: the MPC program being built, plus where each layer's audio comes from
// and how it is to be rendered.
//
// The .PGM only stores sample *names*; everything that turns a file on the
// computer into that named WAV - the source path, trim points, normalise,
// fades - lives here and is saved in the project file (.1kit, JSON).
#pragma once

#include "../core/Json.h"
#include "../dsp/Render.h"
#include "../mpc/Program.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace onethou::project {

struct LayerSource {
    std::string path;                 // empty = layer unused
    dsp::RenderSettings render;
    // The name the sample gets on the MPC. Empty = derive from the file name.
    std::string mpcName;

    bool empty() const { return path.empty(); }
};

struct Kit {
    std::string name = "NEW KIT";
    mpc::Program program;
    std::array<std::array<LayerSource, mpc::kLayers>, mpc::kPads> sources;

    // Defaults new layers get.
    dsp::RenderSettings defaultRender;

    void clearPad(int pad);
    void clearAll();
    // Puts a file on a pad's first empty layer (or `layer` if >= 0).
    void assign(int pad, const std::string& path, int layer = -1);
    int usedPads() const;
};

acm::JsonValue toJson(const Kit& kit);
bool fromJson(const acm::JsonValue& json, Kit& kit, std::string* error = nullptr);

bool saveKit(const std::string& path, const Kit& kit, std::string* error = nullptr);
bool loadKit(const std::string& path, Kit& kit, std::string* error = nullptr);

// Opens an existing .PGM. Layer sources are pointed at NAME.WAV beside it
// when that file exists.
bool importPgm(const std::string& path, Kit& kit, std::string* error = nullptr);

// -- export ------------------------------------------------------------------

struct ExportReport {
    bool ok = false;
    int samplesWritten = 0;
    int programsWritten = 0;
    std::vector<std::string> warnings;
    std::string error;
    std::string folder;
};

// Progress 0..1 and a short status. May be called from a worker thread.
using ProgressFn = std::function<void(float progress, const std::string& status)>;

// Writes NAME.PGM and one 16-bit/44.1 kHz WAV per used layer into `folder`.
ExportReport exportKit(const Kit& kit, const std::string& folder, const ProgressFn& progress = {});

// Shared by every exporter: renders a source and writes it under a unique
// MPC name into `folder`. Returns the MPC name, or empty on failure.
struct SampleWriter {
    std::string folder;
    std::vector<std::string> takenNames;
    // Source path + settings -> name already written, so a file used twice is
    // written once.
    std::vector<std::pair<std::string, std::string>> written;
    ExportReport* report = nullptr;

    std::string write(const std::string& sourcePath, const dsp::RenderSettings& render,
                      const std::string& preferredName);
};

// A stable key for "this file rendered this way".
std::string renderKey(const std::string& path, const dsp::RenderSettings& render);

} // namespace onethou::project
