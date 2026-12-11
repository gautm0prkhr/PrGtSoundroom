#pragma once

#include "prgt/engine/audio_engine.hpp"
#include "prgt/host/instrument.hpp"
#include "prgt/mixer/mixer.hpp"
#include "prgt/sequencer/sequencer.hpp"
#include <string>
#include <vector>

namespace prgt {

struct AssistantResult {
    bool executed = false;
    std::string reply;
    bool requestHostSync = false;
    bool requestDumpLogger = false;
    bool requestSplitStems = false;
};

// PrGt Copilot — Offline natural-language DAW command interpreter
class StudioAssistant {
public:
    static AssistantResult executeCommand(const std::string& rawCommand,
                                          AudioEngine& engine,
                                          Sequencer& sequencer,
                                          Mixer& mixer,
                                          PluginHost& host,
                                          int selectedChannel,
                                          int selectedMixerTrack);
};

} // namespace prgt
