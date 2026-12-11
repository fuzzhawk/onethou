#include "Kit.h"

#include "../audio/Loader.h"
#include "../core/FileIo.h"

#include <algorithm>
#include <cstdio>

namespace onethou::project {

using acm::JsonValue;

void Kit::clearPad(int pad) {
    if (pad < 0 || pad >= mpc::kPads) return;
    for (int l = 0; l < mpc::kLayers; ++l) {
        sources[static_cast<std::size_t>(pad)][static_cast<std::size_t>(l)] = {};
        program.pads[static_cast<std::size_t>(pad)].layers[static_cast<std::size_t>(l)] = {};
    }
}

void Kit::clearAll() {
    const auto render = defaultRender;
    *this = Kit{};
    defaultRender = render;
}

void Kit::assign(int pad, const std::string& path, int layer) {
    if (pad < 0 || pad >= mpc::kPads) return;
    auto& padSources = sources[static_cast<std::size_t>(pad)];
    if (layer < 0) {
        layer = 0;
        for (int l = 0; l < mpc::kLayers; ++l)
            if (padSources[static_cast<std::size_t>(l)].empty()) { layer = l; break; }
    }
    layer = std::clamp(layer, 0, mpc::kLayers - 1);
    LayerSource& src = padSources[static_cast<std::size_t>(layer)];
    src.path = path;
    src.render = defaultRender;
    src.mpcName = mpc::sanitiseName(acm::pathStem(path));
    auto& l = program.pads[static_cast<std::size_t>(pad)].layers[static_cast<std::size_t>(layer)];
    l.name = src.mpcName;
}

int Kit::usedPads() const {
    int n = 0;
    for (int p = 0; p < mpc::kPads; ++p)
        for (const auto& s : sources[static_cast<std::size_t>(p)])
            if (!s.empty()) { ++n; break; }
    return n;
}

// -- JSON ---------------------------------------------------------------------

namespace {

JsonValue renderToJson(const dsp::RenderSettings& r) {
    JsonValue j = JsonValue::object();
    j.set("trimStart", r.trimStart);
    j.set("trimEnd", r.trimEnd);
    j.set("fadeInMs", r.fadeInMs);
    j.set("fadeOutMs", r.fadeOutMs);
    j.set("normalise", r.normalise);
    j.set("normaliseDb", r.normaliseDb);
    j.set("gainDb", r.gainDb);
    j.set("reverse", r.reverse);
    j.set("forceMono", r.forceMono);
    j.set("trimSilenceDb", r.trimSilenceDb);
    return j;
}

dsp::RenderSettings renderFromJson(const JsonValue& j) {
    dsp::RenderSettings r;
    r.trimStart = j.getInt64("trimStart", 0);
    r.trimEnd = j.getInt64("trimEnd", 0);
    r.fadeInMs = j.getFloat("fadeInMs", 0.0f);
    r.fadeOutMs = j.getFloat("fadeOutMs", 3.0f);
    r.normalise = j.getBool("normalise", true);
    r.normaliseDb = j.getFloat("normaliseDb", -0.3f);
    r.gainDb = j.getFloat("gainDb", 0.0f);
    r.reverse = j.getBool("reverse", false);
    r.forceMono = j.getBool("forceMono", false);
    r.trimSilenceDb = j.getFloat("trimSilenceDb", -120.0f);
    return r;
}

JsonValue filterToJson(const mpc::Filter& f) {
    JsonValue j = JsonValue::object();
    j.set("type", static_cast<int>(f.type));
    j.set("freq", f.frequency);
    j.set("res", f.resonance);
    j.set("velToFreq", f.velocityToFrequency);
    return j;
}

mpc::Filter filterFromJson(const JsonValue* j) {
    mpc::Filter f;
    if (!j) return f;
    f.type = static_cast<mpc::FilterType>(std::clamp(j->getInt("type", 0), 0, 4));
    f.frequency = j->getInt("freq", 100);
    f.resonance = j->getInt("res", 0);
    f.velocityToFrequency = j->getInt("velToFreq", 0);
    return f;
}

} // namespace

JsonValue toJson(const Kit& kit) {
    JsonValue root = JsonValue::object();
    root.set("format", "onethou kit");
    root.set("version", 1);
    root.set("name", kit.name);
    root.set("midiProgramChange", kit.program.midiProgramChange);
    root.set("defaultRender", renderToJson(kit.defaultRender));

    JsonValue pads = JsonValue::array();
    for (int p = 0; p < mpc::kPads; ++p) {
        const auto& pad = kit.program.pads[static_cast<std::size_t>(p)];
        JsonValue jp = JsonValue::object();
        jp.set("note", kit.program.padNote[static_cast<std::size_t>(p)]);
        jp.set("voiceOverlap", static_cast<int>(pad.voiceOverlap));
        jp.set("muteGroup", pad.muteGroup);
        jp.set("attack", pad.attack);
        jp.set("decay", pad.decay);
        jp.set("decayMode", static_cast<int>(pad.decayMode));
        jp.set("velToLevel", pad.velocityToLevel);
        jp.set("filter1", filterToJson(pad.filter1));
        jp.set("filter2", filterToJson(pad.filter2));
        jp.set("level", pad.mixerLevel);
        jp.set("pan", pad.mixerPan);
        jp.set("output", static_cast<int>(pad.output));
        jp.set("fxSend", static_cast<int>(pad.fxSend));
        jp.set("fxLevel", pad.fxSendLevel);
        jp.set("attenuation", static_cast<int>(pad.filterAttenuation));

        JsonValue layers = JsonValue::array();
        for (int l = 0; l < mpc::kLayers; ++l) {
            const auto& layer = pad.layers[static_cast<std::size_t>(l)];
            const auto& src = kit.sources[static_cast<std::size_t>(p)][static_cast<std::size_t>(l)];
            JsonValue jl = JsonValue::object();
            jl.set("path", src.path);
            jl.set("mpcName", src.mpcName);
            jl.set("level", layer.level);
            jl.set("rangeLower", layer.rangeLower);
            jl.set("rangeUpper", layer.rangeUpper);
            jl.set("tuning", layer.tuning);
            jl.set("playMode", static_cast<int>(layer.playMode));
            jl.set("render", renderToJson(src.render));
            layers.push(std::move(jl));
        }
        jp.set("layers", std::move(layers));
        pads.push(std::move(jp));
    }
    root.set("pads", std::move(pads));

    JsonValue sliders = JsonValue::array();
    for (const auto& s : kit.program.sliders) {
        JsonValue js = JsonValue::object();
        js.set("pad", s.pad);
        js.set("parameter", static_cast<int>(s.parameter));
        js.set("tuneLow", s.tuneLow);
        js.set("tuneHigh", s.tuneHigh);
        js.set("filterLow", s.filterLow);
        js.set("filterHigh", s.filterHigh);
        js.set("layerLow", s.layerLow);
        js.set("layerHigh", s.layerHigh);
        js.set("attackLow", s.attackLow);
        js.set("attackHigh", s.attackHigh);
        js.set("decayLow", s.decayLow);
        js.set("decayHigh", s.decayHigh);
        sliders.push(std::move(js));
    }
    root.set("sliders", std::move(sliders));
    return root;
}

bool fromJson(const JsonValue& root, Kit& out, std::string* error) {
    if (root.getString("format") != "onethou kit") {
        if (error) *error = "not an onethou kit file";
        return false;
    }
    Kit kit;
    kit.name = root.getString("name", "NEW KIT");
    kit.program.midiProgramChange = root.getInt("midiProgramChange", 0);
    if (const auto* r = root.find("defaultRender")) kit.defaultRender = renderFromJson(*r);

    if (const auto* pads = root.find("pads"); pads && pads->isArray()) {
        for (std::size_t p = 0; p < pads->size() && p < mpc::kPads; ++p) {
            const JsonValue& jp = pads->at(p);
            auto& pad = kit.program.pads[p];
            kit.program.padNote[p] = jp.getInt("note", mpc::defaultPadNotes()[p]);
            pad.voiceOverlap = jp.getInt("voiceOverlap", 0) ? mpc::VoiceOverlap::Mono : mpc::VoiceOverlap::Poly;
            pad.muteGroup = jp.getInt("muteGroup", 0);
            pad.attack = jp.getInt("attack", 0);
            pad.decay = jp.getInt("decay", 5);
            pad.decayMode = jp.getInt("decayMode", 0) ? mpc::DecayMode::Start : mpc::DecayMode::End;
            pad.velocityToLevel = jp.getInt("velToLevel", 100);
            pad.filter1 = filterFromJson(jp.find("filter1"));
            pad.filter2 = filterFromJson(jp.find("filter2"));
            pad.mixerLevel = jp.getInt("level", 100);
            pad.mixerPan = jp.getInt("pan", 50);
            pad.output = static_cast<mpc::Output>(std::clamp(jp.getInt("output", 0), 0, 2));
            pad.fxSend = static_cast<mpc::FxSend>(std::clamp(jp.getInt("fxSend", 0), 0, 2));
            pad.fxSendLevel = jp.getInt("fxLevel", 0);
            pad.filterAttenuation = static_cast<mpc::Attenuation>(std::clamp(jp.getInt("attenuation", 0), 0, 2));

            if (const auto* layers = jp.find("layers"); layers && layers->isArray()) {
                for (std::size_t l = 0; l < layers->size() && l < mpc::kLayers; ++l) {
                    const JsonValue& jl = layers->at(l);
                    auto& layer = pad.layers[l];
                    auto& src = kit.sources[p][l];
                    src.path = jl.getString("path");
                    src.mpcName = jl.getString("mpcName");
                    if (const auto* r = jl.find("render")) src.render = renderFromJson(*r);
                    layer.name = src.path.empty() ? std::string{} : src.mpcName;
                    layer.level = jl.getInt("level", 100);
                    layer.rangeLower = jl.getInt("rangeLower", 0);
                    layer.rangeUpper = jl.getInt("rangeUpper", 127);
                    layer.tuning = jl.getInt("tuning", 0);
                    layer.playMode = jl.getInt("playMode", 0) ? mpc::PlayMode::NoteOn : mpc::PlayMode::OneShot;
                }
            }
        }
    }

    if (const auto* sliders = root.find("sliders"); sliders && sliders->isArray()) {
        for (std::size_t i = 0; i < sliders->size() && i < 2; ++i) {
            const JsonValue& js = sliders->at(i);
            auto& s = kit.program.sliders[i];
            s.pad = js.getInt("pad", 0);
            s.parameter = static_cast<mpc::SliderParameter>(std::clamp(js.getInt("parameter", 0), 0, 4));
            s.tuneLow = js.getInt("tuneLow", -120);
            s.tuneHigh = js.getInt("tuneHigh", 120);
            s.filterLow = js.getInt("filterLow", -50);
            s.filterHigh = js.getInt("filterHigh", 50);
            s.layerLow = js.getInt("layerLow", 0);
            s.layerHigh = js.getInt("layerHigh", 127);
            s.attackLow = js.getInt("attackLow", 0);
            s.attackHigh = js.getInt("attackHigh", 100);
            s.decayLow = js.getInt("decayLow", 0);
            s.decayHigh = js.getInt("decayHigh", 100);
        }
    }

    mpc::clampProgram(kit.program);
    out = std::move(kit);
    return true;
}

bool saveKit(const std::string& path, const Kit& kit, std::string* error) {
    return acm::writeFileText(path, toJson(kit).dump(2), error);
}

bool loadKit(const std::string& path, Kit& kit, std::string* error) {
    std::string text;
    if (!acm::readFileText(path, text, error)) return false;
    std::string parseError;
    const JsonValue json = JsonValue::parse(text, &parseError);
    if (!parseError.empty()) {
        if (error) *error = "the kit file is damaged: " + parseError;
        return false;
    }
    return fromJson(json, kit, error);
}

bool importPgm(const std::string& path, Kit& kit, std::string* error) {
    std::vector<std::uint8_t> bytes;
    if (!acm::readFileBytes(path, bytes, error)) return false;
    mpc::Program program;
    if (!mpc::readProgram(bytes.data(), bytes.size(), program, error)) return false;

    Kit result;
    result.defaultRender = kit.defaultRender;
    result.name = mpc::sanitiseName(acm::pathStem(path));
    result.program = program;

    const std::string folder = acm::pathParent(path);
    for (int p = 0; p < mpc::kPads; ++p)
        for (int l = 0; l < mpc::kLayers; ++l) {
            const auto& layer = program.pads[static_cast<std::size_t>(p)].layers[static_cast<std::size_t>(l)];
            if (layer.empty()) continue;
            auto& src = result.sources[static_cast<std::size_t>(p)][static_cast<std::size_t>(l)];
            src.mpcName = layer.name;
            // Samples already made for the MPC: keep them as they are.
            src.render = dsp::RenderSettings{};
            src.render.normalise = false;
            src.render.fadeOutMs = 0.0f;
            for (const char* ext : { ".WAV", ".wav", ".Wav" }) {
                const std::string candidate = acm::pathJoin(folder, layer.name + ext);
                if (acm::fileExists(candidate)) { src.path = candidate; break; }
            }
            // A layer whose WAV is missing is kept by name: re-exporting will
            // warn about it rather than silently dropping it.
            if (src.path.empty()) src.path = acm::pathJoin(folder, layer.name + ".WAV");
        }
    kit = std::move(result);
    return true;
}

// -- export ---------------------------------------------------------------------

std::string renderKey(const std::string& path, const dsp::RenderSettings& r) {
    char text[256];
    std::snprintf(text, sizeof(text), "|%lld|%lld|%.2f|%.2f|%d|%.2f|%.2f|%d|%d|%.1f",
                  static_cast<long long>(r.trimStart), static_cast<long long>(r.trimEnd),
                  r.fadeInMs, r.fadeOutMs, r.normalise ? 1 : 0, r.normaliseDb, r.gainDb,
                  r.reverse ? 1 : 0, r.forceMono ? 1 : 0, r.trimSilenceDb);
    return path + text;
}

std::string SampleWriter::write(const std::string& sourcePath, const dsp::RenderSettings& render,
                                const std::string& preferredName) {
    const std::string key = renderKey(sourcePath, render);
    for (const auto& [k, name] : written)
        if (k == key) return name;

    std::string loadError;
    auto source = audio::loadAudio(sourcePath, &loadError);
    if (!source) {
        if (report) report->warnings.push_back(acm::pathLeaf(sourcePath) + ": " + loadError);
        return {};
    }
    auto rendered = dsp::renderForMpc(*source, render);
    if (!rendered) {
        if (report) report->warnings.push_back(acm::pathLeaf(sourcePath) + ": could not render");
        return {};
    }

    const std::string name = mpc::uniqueName(
        preferredName.empty() ? acm::pathStem(sourcePath) : preferredName, takenNames);
    std::string writeError;
    if (!dsp::writeWav16(acm::pathJoin(folder, name + ".WAV"), *rendered, &writeError)) {
        if (report) report->warnings.push_back(name + ".WAV: " + writeError);
        return {};
    }
    if (report) ++report->samplesWritten;
    written.emplace_back(key, name);
    return name;
}

ExportReport exportKit(const Kit& kit, const std::string& folder, const ProgressFn& progress) {
    ExportReport report;
    report.folder = folder;
    if (!acm::createDirectories(folder)) {
        report.error = "could not create " + folder;
        return report;
    }

    SampleWriter writer;
    writer.folder = folder;
    writer.report = &report;

    mpc::Program program = kit.program;
    int total = 0, done = 0;
    for (const auto& pad : kit.sources)
        for (const auto& s : pad)
            if (!s.empty()) ++total;

    for (int p = 0; p < mpc::kPads; ++p)
        for (int l = 0; l < mpc::kLayers; ++l) {
            const auto& src = kit.sources[static_cast<std::size_t>(p)][static_cast<std::size_t>(l)];
            auto& layer = program.pads[static_cast<std::size_t>(p)].layers[static_cast<std::size_t>(l)];
            if (src.empty()) {
                layer.name.clear();
                continue;
            }
            if (progress)
                progress(static_cast<float>(done) / static_cast<float>(std::max(1, total)),
                         mpc::padLabel(p) + "  " + acm::pathLeaf(src.path));
            layer.name = writer.write(src.path, src.render, src.mpcName);
            ++done;
        }

    const std::string pgmName = mpc::sanitiseName(kit.name.empty() ? "KIT" : kit.name);
    const auto bytes = mpc::writeProgram(program);
    std::string writeError;
    if (!acm::writeFileBytes(acm::pathJoin(folder, (pgmName.empty() ? "KIT" : pgmName) + ".PGM"),
                             bytes.data(), bytes.size(), &writeError)) {
        report.error = writeError;
        return report;
    }
    report.programsWritten = 1;
    report.ok = true;
    if (progress) progress(1.0f, "done");
    return report;
}

} // namespace onethou::project
