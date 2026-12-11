#include "prgt/ui/studio_assistant.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace prgt {

namespace {

std::string toLower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

double extractFirstNumber(const std::string& s, double fallback) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(s[i])) ||
            (s[i] == '-' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])))) {
            char* end = nullptr;
            double v = std::strtod(s.c_str() + i, &end);
            if (end != s.c_str() + i) return v;
        }
    }
    return fallback;
}

int findTrackFromCommand(const std::string& cmd, const Mixer& mixer, int fallbackTrack) {
    if (contains(cmd, "master")) return 0;
    const size_t trkPos = cmd.find("track ");
    if (trkPos != std::string::npos) {
        int n = static_cast<int>(extractFirstNumber(cmd.substr(trkPos + 6), fallbackTrack));
        return (std::max)(0, (std::min)(kMaxMixerTracks - 1, n));
    }
    for (int i = 1; i < 16; ++i) {
        const std::string tname = toLower(mixer.track(i).name);
        if (!tname.empty() && contains(cmd, tname)) return i;
    }
    return fallbackTrack;
}

std::string matchEffectName(const std::string& cmd) {
    struct Alias { const char* key; const char* fx; };
    static constexpr Alias kAliases[] = {
        {"luxeverb", "PrGt LuxeVerb"}, {"shimmer", "PrGt LuxeVerb"},
        {"reverb", "PrGt Reverb 2"}, {"delay", "PrGt Delay 3"},
        {"limiter", "PrGt Limiter"}, {"pressure", "PrGt Pressure"}, {"comp", "PrGt Pressure"},
        {"eq", "PrGt Parametric EQ 2"}, {"clipper", "PrGt Soft Clipper"},
        {"waveshaper", "PrGt WaveShaper"}, {"distort", "PrGt WaveShaper"},
        {"chorus", "PrGt Chorus"}, {"filter", "PrGt Love Filter"},
        {"gross", "PrGt Gross Time"}, {"maximus", "PrGt Maximus"},
        {"soundgood", "PrGt Soundgoodizer"}, {"vocod", "PrGt Vocodex"},
        {"pitchhiker", "PrGt PitchHiker"}, {"harmon", "PrGt PitchHiker"},
        {"pitcher", "PrGt Pitcher"}, {"autotune", "PrGt Pitcher"},
        {"transient", "PrGt Transient Processor"}, {"convolver", "PrGt Convolver"},
        {"stereo", "PrGt Stereo Shaper"}, {"phaser", "PrGt Phaser"},
        {"flanger", "PrGt Flanger"}, {"bitcrush", "PrGt Bitcrusher"}, {"lofi", "PrGt Bitcrusher"},
        {"emphas", "PrGt Emphasizer"}, {"effector", "PrGt Effector"},
        {"freq", "PrGt Frequency Shifter"}
    };
    for (const auto& a : kAliases) {
        if (contains(cmd, a.key)) return a.fx;
    }
    return "";
}

} // namespace

AssistantResult StudioAssistant::executeCommand(const std::string& rawCommand,
                                                AudioEngine& engine,
                                                Sequencer& sequencer,
                                                Mixer& mixer,
                                                PluginHost& host,
                                                int selectedChannel,
                                                int selectedMixerTrack) {
    AssistantResult res;
    const std::string cmd = toLower(rawCommand);
    if (cmd.empty()) {
        res.reply = "Type a command like 'set bpm 140', 'add luxeverb to track 2', 'lower bass by 6 db', or 'generate trap loop'.";
        return res;
    }

    // 1. Tempo / BPM
    if (contains(cmd, "bpm") || contains(cmd, "tempo")) {
        const double bpm = (std::max)(40.0, (std::min)(300.0, extractFirstNumber(cmd, 128.0)));
        engine.setBpm(bpm);
        sequencer.state().bpm = bpm;
        res.executed = true;
        res.reply = "Set project tempo to " + std::to_string(static_cast<int>(std::round(bpm))) + " BPM.";
        return res;
    }

    // 2. Genre Loop Starter
    if (contains(cmd, "loop") || contains(cmd, "beat") || contains(cmd, "starter")) {
        GenrePreset g = GenrePreset::Trap;
        std::string gName = "Trap";
        if (contains(cmd, "drill")) { g = GenrePreset::Drill; gName = "Drill"; }
        else if (contains(cmd, "lofi") || contains(cmd, "lo-fi")) { g = GenrePreset::LoFi; gName = "Lo-Fi"; }
        else if (contains(cmd, "house")) { g = GenrePreset::House; gName = "House"; }
        else if (contains(cmd, "hip") || contains(cmd, "boom")) { g = GenrePreset::HipHop; gName = "Hip-Hop"; }
        else if (contains(cmd, "synthwave") || contains(cmd, "80s")) { g = GenrePreset::Synthwave; gName = "Synthwave"; }
        else if (contains(cmd, "dnb") || contains(cmd, "drum")) { g = GenrePreset::DrumAndBass; gName = "Drum & Bass"; }
        sequencer.generateGenreLoop(g);
        engine.setBpm(sequencer.state().bpm);
        engine.setSwing(sequencer.state().swing);
        res.executed = true;
        res.reply = "Generated " + gName + " starter loop at " + std::to_string(static_cast<int>(sequencer.state().bpm)) + " BPM.";
        return res;
    }

    // 3. Chord Progression Generator
    if (contains(cmd, "chord")) {
        const auto mode = contains(cmd, "bottom") ? VoiceLeadingMode::BottomUp : VoiceLeadingMode::TopDown;
        sequencer.generateChordProgression(engine.getTransportSnapshot().activePatternIndex,
                                           selectedChannel, 2, ScaleType::NaturalMinor, mode, 1);
        res.executed = true;
        res.reply = "Generated 4-bar voice-led chord progression on channel " + std::to_string(selectedChannel + 1) + ".";
        return res;
    }

    // 4. Audio Logger Dump & Stem Split
    if (contains(cmd, "logger") || contains(cmd, "recover")) {
        res.executed = true;
        res.requestDumpLogger = true;
        res.reply = "Dumping Audio Logger retrospective buffer into Edison and Stage Timeline.";
        return res;
    }
    if (contains(cmd, "stem") || contains(cmd, "split")) {
        res.executed = true;
        res.requestSplitStems = true;
        res.reply = "Running PrGt 4-Stem Splitter (Drums / Bass / Vocals / Other).";
        return res;
    }

    // 5. Add FX to Track
    if (contains(cmd, "add ") || contains(cmd, "insert ") || contains(cmd, "put ")) {
        const std::string fx = matchEffectName(cmd);
        if (!fx.empty()) {
            const int trk = findTrackFromCommand(cmd, mixer, selectedMixerTrack);
            int slot = 0;
            while (slot < kMaxFxSlots && mixer.track(trk).fxSlots[slot] != nullptr) ++slot;
            if (slot >= kMaxFxSlots) slot = kMaxFxSlots - 1;
            mixer.setEffect(trk, slot, fx);
            res.executed = true;
            res.reply = "Inserted " + fx + " on " + mixer.track(trk).name + " (Track " + std::to_string(trk) + ", Slot " + std::to_string(slot + 1) + ").";
            return res;
        }
        // Check built-in synths
        for (const auto& instName : listBuiltInInstruments()) {
            if (contains(cmd, toLower(instName.substr(5)))) {
                auto presets = listPresetsForInstrument(instName);
                const std::string pr = presets.empty() ? "Default" : presets.front();
                const int trk = static_cast<int>(sequencer.state().channels.size()) + 1;
                const int ch = sequencer.addChannel(instName, instName, pr, trk, true, 0xFF00D4E8);
                host.setChannelInstrument(static_cast<size_t>(ch), instName, pr);
                res.executed = true;
                res.reply = "Added " + instName + " on Channel " + std::to_string(ch + 1) + " -> Mixer Track " + std::to_string(trk) + ".";
                return res;
            }
        }
    }

    // 6. Track Volume Adjustments ("lower bass by 6 db" / "boost kick by 3 db")
    if (contains(cmd, "lower") || contains(cmd, "reduce") || contains(cmd, "boost") || contains(cmd, "raise")) {
        const int trk = findTrackFromCommand(cmd, mixer, selectedMixerTrack);
        const double deltaDb = std::fabs(extractFirstNumber(cmd, 3.0));
        const bool isLower = contains(cmd, "lower") || contains(cmd, "reduce");
        const float mul = dbToGain(static_cast<float>(isLower ? -deltaDb : deltaDb));
        mixer.track(trk).volume = clampf(mixer.track(trk).volume * mul, 0.0f, 1.25f);
        res.executed = true;
        res.reply = std::string(isLower ? "Lowered " : "Boosted ") + mixer.track(trk).name +
                    " (Track " + std::to_string(trk) + ") by " + std::to_string(static_cast<int>(std::round(deltaDb))) + " dB.";
        return res;
    }

    // 7. Mute / Solo / Unmute
    if (contains(cmd, "unmute")) {
        const int trk = findTrackFromCommand(cmd, mixer, selectedMixerTrack);
        mixer.track(trk).muted = false;
        res.executed = true;
        res.reply = "Unmuted " + mixer.track(trk).name + ".";
        return res;
    }
    if (contains(cmd, "mute")) {
        const int trk = findTrackFromCommand(cmd, mixer, selectedMixerTrack);
        mixer.track(trk).muted = true;
        res.executed = true;
        res.reply = "Muted " + mixer.track(trk).name + ".";
        return res;
    }
    if (contains(cmd, "solo")) {
        const int trk = findTrackFromCommand(cmd, mixer, selectedMixerTrack);
        mixer.track(trk).solo = !mixer.track(trk).solo;
        res.executed = true;
        res.reply = std::string(mixer.track(trk).solo ? "Soloed " : "Unsoloed ") + mixer.track(trk).name + ".";
        return res;
    }

    // 8. Metronome & Signal Loom toggles
    if (contains(cmd, "metronome") || contains(cmd, "click")) {
        const bool on = !contains(cmd, "off");
        engine.setMetronome(on, 0.45f);
        res.executed = true;
        res.reply = on ? "Metronome click enabled." : "Metronome click disabled.";
        return res;
    }
    if (contains(cmd, "loom")) {
        mixer.signalLoom().enabled = !contains(cmd, "off");
        res.executed = true;
        res.reply = mixer.signalLoom().enabled ? "Signal Loom modular DSP enabled." : "Signal Loom disabled.";
        return res;
    }

    res.reply = "Command not recognized. Try: 'set bpm 140', 'add luxeverb to track 2', 'lower bass by 6 db', 'add kepler', 'generate drill loop', 'generate chords', or 'dump logger'.";
    return res;
}

} // namespace prgt
