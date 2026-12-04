// File: modules/sequencer/include/prgt/sequencer/project_serializer.hpp
// Purpose: v0.2 Self-contained JSON serializer/deserializer for open .prgt project files
#pragma once

#include "prgt/sequencer/project_state.hpp"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <variant>
#include <vector>
#include <windows.h>
#include <wincrypt.h>
#include <limits>
#pragma comment(lib, "crypt32.lib")

namespace prgt::sequencer {

namespace json_min {

struct Value {
    using Object = std::map<std::string, Value>;
    using Array  = std::vector<Value>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> data{nullptr};

    [[nodiscard]] bool isObject() const { return std::holds_alternative<Object>(data); }
    [[nodiscard]] bool isArray()  const { return std::holds_alternative<Array>(data); }
    [[nodiscard]] double asNumber(double def = 0.0) const {
        return std::holds_alternative<double>(data) ? std::get<double>(data) : def;
    }
    [[nodiscard]] bool asBool(bool def = false) const {
        return std::holds_alternative<bool>(data) ? std::get<bool>(data) : def;
    }
    [[nodiscard]] std::string asString(const std::string& def = "") const {
        return std::holds_alternative<std::string>(data) ? std::get<std::string>(data) : def;
    }
    [[nodiscard]] const Array& asArray() const {
        static const Array kEmpty{};
        return std::holds_alternative<Array>(data) ? std::get<Array>(data) : kEmpty;
    }
    [[nodiscard]] const Object& asObject() const {
        static const Object kEmpty{};
        return std::holds_alternative<Object>(data) ? std::get<Object>(data) : kEmpty;
    }
    [[nodiscard]] const Value& at(const std::string& key) const {
        static const Value kNull{};
        if (!isObject()) return kNull;
        const auto& obj = std::get<Object>(data);
        auto it = obj.find(key);
        return (it != obj.end()) ? it->second : kNull;
    }
};

inline std::string escapeString(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    out.push_back('\"');
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    bool parse(Value& out) {
        skipWs();
        if (!parseValue(out)) return false;
        skipWs();
        return pos_ == s_.size();
    }

private:
    void skipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool parseValue(Value& out) {
        skipWs();
        if (pos_ >= s_.size()) return false;
        const char c = s_[pos_];
        if (c == '{') return parseObject(out);
        if (c == '[') return parseArray(out);
        if (c == '\"') {
            std::string str;
            if (!parseString(str)) return false;
            out.data = std::move(str);
            return true;
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0)  { pos_ += 4; out.data = true; return true; }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out.data = false; return true; }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0)  { pos_ += 4; out.data = nullptr; return true; }
        return parseNumber(out);
    }

    bool parseString(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '\"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '\"') return true;
            if (c == '\\' && pos_ < s_.size()) {
                char esc = s_[pos_++];
                if (esc == 'n') out.push_back('\n');
                else if (esc == 'r') out.push_back('\r');
                else if (esc == 't') out.push_back('\t');
                else out.push_back(esc);
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNumber(Value& out) {
        const std::size_t start = pos_;
        if (pos_ < s_.size() && (s_[pos_] == '-' || s_[pos_] == '+')) ++pos_;
        bool digits = false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) { ++pos_; digits = true; }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) { ++pos_; digits = true; }
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '-' || s_[pos_] == '+')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (!digits) return false;
        try {
            out.data = std::stod(s_.substr(start, pos_ - start));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool parseArray(Value& out) {
        ++pos_; // '['
        Value::Array arr;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; out.data = std::move(arr); return true; }
        while (pos_ < s_.size()) {
            Value elem;
            if (!parseValue(elem)) return false;
            arr.push_back(std::move(elem));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; out.data = std::move(arr); return true; }
            return false;
        }
        return false;
    }

    bool parseObject(Value& out) {
        ++pos_; // '{'
        Value::Object obj;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; out.data = std::move(obj); return true; }
        while (pos_ < s_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            Value val;
            if (!parseValue(val)) return false;
            obj.emplace(std::move(key), std::move(val));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; out.data = std::move(obj); return true; }
            return false;
        }
        return false;
    }

    const std::string& s_;
    std::size_t pos_ = 0;
};

} // namespace json_min

class PrgtProjectSerializer {
    static bool encodeChannel(const std::vector<float>& samples, std::string& encoded) {
        encoded.clear();
        if (samples.empty()) return true;
        if (samples.size() > std::numeric_limits<DWORD>::max() / sizeof(float)) return false;
        const auto size = static_cast<DWORD>(samples.size() * sizeof(float));
        const auto bytes = reinterpret_cast<const BYTE*>(samples.data());
        constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
        DWORD length = 0;
        if (!CryptBinaryToStringA(bytes, size, flags, nullptr, &length)) return false;
        encoded.resize(length);
        if (!CryptBinaryToStringA(bytes, size, flags, encoded.data(), &length)) return false;
        encoded.resize(length);
        return true;
    }

    static bool decodeChannel(const json_min::Value& value, std::vector<float>& samples) {
        const auto* text = std::get_if<std::string>(&value.data);
        if (!text || text->size() > std::numeric_limits<DWORD>::max()) return false;
        if (text->empty()) return true;
        const auto length = static_cast<DWORD>(text->size());
        constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT;
        DWORD bytes = 0;
        if (!CryptStringToBinaryA(text->data(), length, flags, nullptr, &bytes, nullptr, nullptr)
            || bytes % sizeof(float) != 0) return false;
        samples.resize(bytes / sizeof(float));
        return CryptStringToBinaryA(text->data(), length, flags,
            reinterpret_cast<BYTE*>(samples.data()), &bytes, nullptr, nullptr) != FALSE;
    }

public:
    static bool saveToFile(ProjectState& project, const std::filesystem::path& path, std::string& outError) {
        std::lock_guard<std::mutex> lock(project.mutex());
        std::ostringstream os;
        os << std::fixed << std::setprecision(4);

        os << "{\n";
        os << "  \"format\": \"PrGtSoundroomProject\",\n";
        os << "  \"version\": \"0.5.0\",\n";
        os << "  \"bpm\": " << project.transport().bpm() << ",\n";
        os << "  \"playbackMode\": " << static_cast<int>(project.playbackMode()) << ",\n";

        os << "  \"audioAssets\": [";
        for (size_t i = 0; i < project.audioClips().size(); ++i) {
            const auto& asset = project.audioClips()[i];
            std::string left, right;
            if (!asset.audio || !encodeChannel(asset.audio->left, left) || !encodeChannel(asset.audio->right, right)) {
                outError = "Could not encode audio clip: " + asset.name;
                return false;
            }
            if (i) os << ',';
            os << "{\"name\":" << json_min::escapeString(asset.name)
               << ",\"path\":" << json_min::escapeString(asset.sourcePath)
               << ",\"strip\":" << asset.stripIndex << ",\"gain\":" << asset.gain
               << ",\"rate\":" << asset.audio->sampleRate
               << ",\"left\":\"" << left << "\",\"right\":\"" << right << "\"}";
        }
        os << "],\n";

        // Instruments
        os << "  \"instruments\": [\n";
        for (std::size_t i = 0; i < project.instruments().size(); ++i) {
            const auto& inst = project.instruments()[i];
            const std::string pid = inst.plugin ? inst.plugin->pluginId() : "prgt.native.subsynth";
            os << "    {\"name\": " << json_min::escapeString(inst.name)
               << ", \"pluginId\": " << json_min::escapeString(pid)
               << ", \"sourcePath\": " << json_min::escapeString(inst.sourcePath)
               << ", \"stripIndex\": " << inst.stripIndex
               << ", \"gain\": " << inst.gain
               << ", \"pan\": " << inst.pan
               << ", \"muted\": " << (inst.muted ? "true" : "false")
               << ", \"solo\": " << (inst.solo ? "true" : "false")
               << ", \"defaultPitch\": " << static_cast<int>(inst.defaultPitch)
               << ", \"params\": [";
            if (inst.plugin) {
                const uint32_t pc = inst.plugin->parameterCount();
                for (uint32_t p = 0; p < pc; ++p) {
                    if (p > 0) os << ", ";
                    os << inst.plugin->getParameter(p);
                }
            }
            os << "]}" << (i + 1 < project.instruments().size() ? "," : "") << "\n";
        }
        os << "  ],\n";

        // Motifs
        os << "  \"motifs\": [\n";
        for (std::size_t mi = 0; mi < project.motifs().size(); ++mi) {
            const auto& m = project.motifs()[mi];
            os << "    {\"id\": " << m.id
               << ", \"name\": " << json_min::escapeString(m.name)
               << ", \"lengthTicks\": " << m.lengthTicks << ",\n";
            os << "      \"pulseRows\": [\n";
            for (std::size_t ri = 0; ri < m.pulseRows.size(); ++ri) {
                const auto& r = m.pulseRows[ri];
                os << "        {\"inst\": " << r.instrumentIndex
                   << ", \"pitch\": " << static_cast<int>(r.defaultPitch)
                   << ", \"swing\": " << r.swing
                   << ", \"steps\": [";
                for (std::size_t si = 0; si < r.stepVelocities.size(); ++si) {
                    if (si > 0) os << ",";
                    os << static_cast<int>(r.stepVelocities[si]);
                }
                os << "]}" << (ri + 1 < m.pulseRows.size() ? "," : "") << "\n";
            }
            os << "      ],\n";
            os << "      \"notes\": [\n";
            for (std::size_t ni = 0; ni < m.notes.size(); ++ni) {
                const auto& n = m.notes[ni];
                os << "        {\"inst\": " << n.instrumentIndex
                   << ", \"pitch\": " << static_cast<int>(n.pitch)
                   << ", \"vel\": " << static_cast<int>(n.velocity)
                   << ", \"start\": " << n.startTick
                   << ", \"dur\": " << n.durationTicks << "}"
                   << (ni + 1 < m.notes.size() ? "," : "") << "\n";
            }
            os << "      ]\n";
            os << "    }" << (mi + 1 < project.motifs().size() ? "," : "") << "\n";
        }
        os << "  ],\n";

        // Modulation Curves
        os << "  \"curves\": [\n";
        for (std::size_t ci = 0; ci < project.curves().size(); ++ci) {
            const auto& c = project.curves()[ci];
            os << "    {\"id\": " << c.id
               << ", \"name\": " << json_min::escapeString(c.name)
               << ", \"targetType\": " << static_cast<int>(c.targetType)
               << ", \"targetIndex\": " << c.targetIndex
               << ", \"paramIndex\": " << c.paramIndex
               << ", \"lengthTicks\": " << c.lengthTicks
               << ", \"points\": [";
            for (std::size_t pi = 0; pi < c.points.size(); ++pi) {
                if (pi > 0) os << ", ";
                os << "{\"t\": " << c.points[pi].tick
                   << ", \"v\": " << c.points[pi].value
                   << ", \"tn\": " << c.points[pi].tension << "}";
            }
            os << "]}" << (ci + 1 < project.curves().size() ? "," : "") << "\n";
        }
        os << "  ],\n";

        // Stage Timeline Clips
        os << "  \"stageClips\": [\n";
        const auto& clips = project.timeline().clips();
        for (std::size_t i = 0; i < clips.size(); ++i) {
            const auto& c = clips[i];
            os << "    {\"lane\": " << c.laneIndex
               << ", \"type\": " << static_cast<int>(c.type)
               << ", \"resId\": " << c.resourceId
               << ", \"start\": " << c.startTick
               << ", \"len\": " << c.lengthTicks << "}"
               << (i + 1 < clips.size() ? "," : "") << "\n";
        }
        os << "  ],\n";

        // Console Strips (first 17 active strips)
        os << "  \"strips\": [\n";
        constexpr uint32_t kSaveStrips = 17;
        for (uint32_t i = 0; i < kSaveStrips; ++i) {
            const auto& s = project.console().strip(i);
            const auto& eq = s.eq.params();
            const auto& sc = s.comp.params();
            os << "    {\"idx\": " << i
               << ", \"name\": " << json_min::escapeString(s.name)
               << ", \"gain\": " << s.gain
               << ", \"pan\": " << s.pan
               << ", \"width\": " << s.stereoWidth
               << ", \"muted\": " << (s.muted ? "true" : "false")
               << ", \"eqLow\": " << eq.lowGainDb
               << ", \"eqMid\": " << eq.midGainDb
               << ", \"eqHigh\": " << eq.highGainDb
               << ", \"compOn\": " << (sc.enabled ? "true" : "false")
               << ", \"compKey\": " << (sc.useExternalKey ? "true" : "false")
               << ", \"compThresh\": " << sc.thresholdDb
               << ", \"compRatio\": " << sc.ratio << "}"
               << (i + 1 < kSaveStrips ? "," : "") << "\n";
        }
        os << "  ]\n";
        os << "}\n";

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            outError = "Could not open file for writing: " + path.string();
            return false;
        }
        file << os.view();
        file.close();
        if (!file) {
            outError = "Could not finish writing project: " + path.string();
            return false;
        }
        return true;
    }

    static bool loadFromFile(ProjectState& project, const std::filesystem::path& path, std::string& outError) {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            outError = "Could not open .prgt file: " + path.string();
            return false;
        }
        std::ostringstream ss;
        ss << file.rdbuf();
        const std::string text = ss.str();

        json_min::Value root;
        json_min::Parser parser(text);
        if (!parser.parse(root) || !root.isObject()) {
            outError = "Malformed JSON in .prgt project file.";
            return false;
        }
        if (root.at("format").asString() != "PrGtSoundroomProject") {
            outError = "File is not a valid PrGtSoundroomProject (.prgt) file.";
            return false;
        }

        std::vector<AudioClipAsset> assets;
        if (root.asObject().contains("audioAssets") && !root.at("audioAssets").isArray()) {
            outError = "Invalid audio asset list.";
            return false;
        }
        for (const auto& item : root.at("audioAssets").asArray()) {
            auto wav = std::make_shared<engine::WavAudioData>();
            wav->sampleRate = item.at("rate").asNumber();
            const double strip = item.at("strip").asNumber(6);
            if (wav->sampleRate <= 0 || strip < 0 || strip >= mixer::ConsoleDeck::kNumStrips ||
                !decodeChannel(item.at("left"), wav->left) || !decodeChannel(item.at("right"), wav->right)
                || wav->left.size() != wav->right.size()) {
                outError = "Invalid embedded audio clip.";
                return false;
            }
            AudioClipAsset asset;
            asset.id = static_cast<uint32_t>(assets.size() + 1);
            asset.name = item.at("name").asString();
            asset.sourcePath = item.at("path").asString();
            asset.stripIndex = static_cast<uint32_t>(strip);
            asset.gain = static_cast<float>(item.at("gain").asNumber(1.0));
            asset.audio = std::move(wav);
            assets.push_back(std::move(asset));
        }
        {
            std::lock_guard<std::mutex> lock(project.mutex());
            project.audioClips() = std::move(assets);
            const double sr = project.transport().sampleRate();
            project.transport().setBpm(root.at("bpm").asNumber(126.0));
            project.instruments().clear();
            project.motifs().clear();
            project.curves().clear();
            project.timeline().clear();
            project.history().clear();

            // Rebuild Instruments
            for (const auto& iv : root.at("instruments").asArray()) {
                InstrumentSlot slot{};
                slot.id           = static_cast<uint32_t>(project.instruments().size());
                slot.name         = iv.at("name").asString("Instrument");
                slot.sourcePath   = iv.at("sourcePath").asString("");
                slot.stripIndex   = static_cast<uint32_t>(iv.at("stripIndex").asNumber(1.0));
                slot.gain         = static_cast<float>(iv.at("gain").asNumber(0.85));
                slot.pan          = static_cast<float>(iv.at("pan").asNumber(0.0));
                slot.muted        = iv.at("muted").asBool(false);
                slot.solo         = iv.at("solo").asBool(false);
                slot.defaultPitch = static_cast<uint8_t>(iv.at("defaultPitch").asNumber(60.0));

                const std::string pid = iv.at("pluginId").asString("prgt.native.subsynth");
                if (pid == "prgt.native.kick")       slot.plugin = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Kick);
                else if (pid == "prgt.native.snare") slot.plugin = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Snare);
                else if (pid == "prgt.native.hihat") slot.plugin = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::ClosedHat);
                else if (pid == "prgt.native.clap")  slot.plugin = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Clap);
                else if (pid == "prgt.native.sampler") {
                    auto smp = std::make_shared<host::PrGtSamplerPlugin>();
                    if (!slot.sourcePath.empty()) {
                        std::string dummyErr;
                        smp->loadSampleFromFile(slot.sourcePath, dummyErr);
                    }
                    slot.plugin = smp;
                } else {
                    slot.plugin = std::make_shared<host::SubSynthPlugin>();
                }

                if (slot.plugin) {
                    slot.plugin->prepare(sr, engine::kMaxBlockSize);
                    const auto& params = iv.at("params").asArray();
                    for (uint32_t p = 0; p < params.size() && p < slot.plugin->parameterCount(); ++p) {
                        slot.plugin->setParameter(p, static_cast<float>(params[p].asNumber(0.5)));
                    }
                }
                project.instruments().push_back(std::move(slot));
            }

            // Rebuild Motifs
            for (const auto& mv : root.at("motifs").asArray()) {
                Motif m{};
                m.id          = static_cast<uint32_t>(mv.at("id").asNumber(1.0));
                m.name        = mv.at("name").asString("Motif");
                m.lengthTicks = mv.at("lengthTicks").asNumber(3840.0);

                for (const auto& rv : mv.at("pulseRows").asArray()) {
                    const uint32_t instIdx = static_cast<uint32_t>(rv.at("inst").asNumber(0.0));
                    const uint8_t pitch    = static_cast<uint8_t>(rv.at("pitch").asNumber(60.0));
                    auto& row = m.ensurePulseRow(instIdx, pitch);
                    row.swing = static_cast<float>(rv.at("swing").asNumber(0.0));
                    const auto& steps = rv.at("steps").asArray();
                    row.resizeSteps(static_cast<uint32_t>(std::max<std::size_t>(4, steps.size())));
                    for (std::size_t si = 0; si < steps.size() && si < row.stepVelocities.size(); ++si) {
                        row.stepVelocities[si] = static_cast<uint8_t>(steps[si].asNumber(0.0));
                    }
                }

                for (const auto& nv : mv.at("notes").asArray()) {
                    m.addNote(static_cast<uint32_t>(nv.at("inst").asNumber(0.0)),
                              static_cast<uint8_t>(nv.at("pitch").asNumber(60.0)),
                              nv.at("start").asNumber(0.0),
                              nv.at("dur").asNumber(240.0),
                              static_cast<uint8_t>(nv.at("vel").asNumber(100.0)));
                }
                project.motifs().push_back(std::move(m));
            }

            // Rebuild Modulation Curves
            for (const auto& cv : root.at("curves").asArray()) {
                ModulationCurve c{};
                c.id          = static_cast<uint32_t>(cv.at("id").asNumber(1.0));
                c.name        = cv.at("name").asString("Curve");
                c.targetType  = static_cast<ModulationTargetType>(static_cast<int>(cv.at("targetType").asNumber(5.0)));
                c.targetIndex = static_cast<uint32_t>(cv.at("targetIndex").asNumber(0.0));
                c.paramIndex  = static_cast<uint32_t>(cv.at("paramIndex").asNumber(0.0));
                c.lengthTicks = cv.at("lengthTicks").asNumber(3840.0);
                c.points.clear();
                for (const auto& pv : cv.at("points").asArray()) {
                    c.points.push_back({ pv.at("t").asNumber(0.0),
                                         static_cast<float>(pv.at("v").asNumber(0.5)),
                                         static_cast<float>(pv.at("tn").asNumber(0.0)) });
                }
                c.sortPoints();
                project.curves().push_back(std::move(c));
            }

            // Rebuild Stage Clips
            for (const auto& scv : root.at("stageClips").asArray()) {
                project.timeline().addClip(
                    static_cast<uint32_t>(scv.at("lane").asNumber(0.0)),
                    static_cast<ClipType>(static_cast<int>(scv.at("type").asNumber(0.0))),
                    static_cast<uint32_t>(scv.at("resId").asNumber(1.0)),
                    scv.at("start").asNumber(0.0),
                    scv.at("len").asNumber(3840.0));
            }

            // Restore Strip Params
            for (const auto& sv : root.at("strips").asArray()) {
                const uint32_t idx = static_cast<uint32_t>(sv.at("idx").asNumber(0.0));
                if (idx >= mixer::ConsoleDeck::kNumStrips) continue;
                auto& s = project.console().strip(idx);
                s.name        = sv.at("name").asString(s.name);
                s.gain        = static_cast<float>(sv.at("gain").asNumber(0.85));
                s.pan         = static_cast<float>(sv.at("pan").asNumber(0.0));
                s.stereoWidth = static_cast<float>(sv.at("width").asNumber(1.0));
                s.muted       = sv.at("muted").asBool(false);

                auto eq = s.eq.params();
                eq.lowGainDb  = static_cast<float>(sv.at("eqLow").asNumber(0.0));
                eq.midGainDb  = static_cast<float>(sv.at("eqMid").asNumber(0.0));
                eq.highGainDb = static_cast<float>(sv.at("eqHigh").asNumber(0.0));
                s.eq.setParams(eq);

                auto cp = s.comp.params();
                cp.enabled        = sv.at("compOn").asBool(false);
                cp.useExternalKey = sv.at("compKey").asBool(false);
                cp.thresholdDb    = static_cast<float>(sv.at("compThresh").asNumber(-18.0));
                cp.ratio          = static_cast<float>(sv.at("compRatio").asNumber(4.0));
                s.comp.setParams(cp);
            }
        }

        const int pm = static_cast<int>(root.at("playbackMode").asNumber(0.0));
        project.setPlaybackMode(pm == 1 ? PlaybackMode::Stage : PlaybackMode::Motif);
        return true;
    }
};

} // namespace prgt::sequencer
