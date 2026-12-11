#include "prgt/ui/soundroom_app.hpp"
#include "prgt/ui/theme.hpp"
#include "prgt/ui/studio_assistant.hpp"
#include "prgt/engine/stem_splitter.hpp"

#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace prgt::ui {

namespace {

std::string toLowerCopy(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

bool matchesFilter(const std::string& text, const char* query) {
    if (!query || query[0] == '\0') return true;
    return toLowerCopy(text).find(toLowerCopy(query)) != std::string::npos;
}

std::string midiNoteLabel(int note) {
    static const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int oct = (note / 12) - 1;
    return std::string(kNames[note % 12]) + std::to_string(oct);
}

bool isBlackKey(int note) {
    const int n = note % 12;
    return (n == 1 || n == 3 || n == 6 || n == 8 || n == 10);
}

} // namespace

SoundroomApp::SoundroomApp() = default;

SoundroomApp::~SoundroomApp() {
    shutdown();
}

void SoundroomApp::initialize(void* mainWindowHwnd) {
    mainHwnd_ = mainWindowHwnd;
    ApplyObsidianAmberTheme();
    mixer_.prepare(48000.0, 2048);
    host_.prepare(48000.0);
    syncHostWithSequencer();
    host_.scanVst3Directory();
    asioDrivers_ = AsioBackend::enumerateDrivers();
    midiDevices_ = MidiEngine::enumerateInputDevices();

    engine_.setBpm(sequencer_.state().bpm);
    engine_.setSwing(sequencer_.state().swing);
    engine_.setMode(PlaybackMode::Pattern);
    engine_.start(
        [this](AudioBuffer& out, const TransportState& tr, double sT, double eT, std::vector<MidiEvent>& live) {
            audioCallback(out, tr, sT, eT, live);
        },
        256,
        AudioBackendMode::WasapiExclusive
    );
}

void SoundroomApp::shutdown() {
    engine_.midi().closeInputDevice();
    engine_.stopMicCapture();
    engine_.stop();
}

void SoundroomApp::syncHostWithSequencer() {
    std::vector<std::pair<std::string, std::string>> specs;
    for (const auto& ch : sequencer_.state().channels) {
        specs.emplace_back(ch.instrumentType, ch.presetOrSample);
    }
    host_.syncChannels(specs);
}

void SoundroomApp::audioCallback(AudioBuffer& output,
                                 const TransportState& transport,
                                 double startTick,
                                 double endTick,
                                 std::vector<MidiEvent>& liveEvents) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    const size_t frames = output.frames();
    mixer_.clearTrackBuffers(frames);

    // Handle MIDI Learn / CC automation + Live MIDI Overdub Recording
    for (const auto& ev : liveEvents) {
        if (ev.type == MidiType::ControlChange) {
            auto updates = engine_.midi().processCcForLearnAndBindings(ev.note, ev.velocity);
            for (const auto& [trk, param, val] : updates) {
                mixer_.applyAutomation(trk, param, val);
            }
        } else if (ev.type == MidiType::NoteOn && transport.recording && transport.playing) {
            sequencer_.recordLiveNote(transport.activePatternIndex, ev.channelIndex,
                                      startTick, ev.note, ev.velocity, static_cast<double>(kPpq) / 4.0);
        }
    }

    std::vector<MidiEvent> events = liveEvents;
    std::vector<AutomationUpdate> autoUpdates;
    sequencer_.collectEvents(transport, startTick, endTick, static_cast<uint32_t>(frames), events, autoUpdates);

    for (const auto& upd : autoUpdates) {
        mixer_.applyAutomation(upd.mixerTrack, upd.paramName, upd.value);
    }

    for (const auto& ev : events) {
        if (ev.channelIndex < 0 || ev.channelIndex >= static_cast<int>(sequencer_.state().channels.size())) continue;
        if (auto* inst = host_.getChannelInstrument(static_cast<size_t>(ev.channelIndex))) {
            if (ev.type == MidiType::NoteOn) {
                inst->noteOn(ev.note, ev.velocity, ev.pan, ev.finePitch, ev.slide);
            } else if (ev.type == MidiType::NoteOff) {
                inst->noteOff(ev.note);
            }
        }
    }

    const auto& channels = sequencer_.state().channels;
    for (size_t i = 0; i < channels.size(); ++i) {
        if (auto* inst = host_.getChannelInstrument(i)) {
            inst->render(mixer_.track(channels[i].mixerTrack).buffer);
        }
    }

    std::vector<std::pair<int, AudioBuffer>> audioClips;
    sequencer_.renderAudioClips(transport, startTick, endTick, static_cast<uint32_t>(frames), audioClips);
    for (const auto& ac : audioClips) {
        mixer_.track(ac.first).buffer.addFrom(ac.second, 1.0f, 1.0f);
    }

    mixer_.processAndSumToMaster(output, transport.bpm);
}

bool SoundroomApp::exportMixdownWav(const std::string& filePath, double durationSeconds, uint16_t bitsPerSample) {
    return engine_.exportWav(filePath, durationSeconds,
        [this](AudioBuffer& out, const TransportState& tr, double sT, double eT, std::vector<MidiEvent>& live) {
            audioCallback(out, tr, sT, eT, live);
        }, 48000.0, 512, bitsPerSample);
}

int SoundroomApp::exportAllStems(const std::string& outputFolder, double durationSeconds, uint16_t bitsPerSample) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(outputFolder, ec);

    int exportedCount = 0;
    if (exportMixdownWav((fs::path(outputFolder) / "00_Master.wav").string(), durationSeconds, bitsPerSample)) {
        exportedCount++;
    }

    // Export each active channel track isolated by soloing its mixer insert
    std::vector<int> uniqueTracks;
    for (const auto& ch : sequencer_.state().channels) {
        if (std::find(uniqueTracks.begin(), uniqueTracks.end(), ch.mixerTrack) == uniqueTracks.end()) {
            uniqueTracks.push_back(ch.mixerTrack);
        }
    }

    std::array<bool, kMaxMixerTracks> savedSolo{};
    for (int i = 0; i < kMaxMixerTracks; ++i) savedSolo[i] = mixer_.track(i).solo;

    for (int trkIdx : uniqueTracks) {
        for (int i = 1; i < kMaxMixerTracks; ++i) mixer_.track(i).solo = (i == trkIdx);
        char fname[96];
        std::snprintf(fname, sizeof(fname), "Stem_%02d_%s.wav", trkIdx, mixer_.track(trkIdx).name.c_str());
        for (char* p = fname; *p; ++p) { if (*p == ' ' || *p == '/' || *p == '\\') *p = '_'; }
        if (exportMixdownWav((fs::path(outputFolder) / fname).string(), durationSeconds, bitsPerSample)) {
            exportedCount++;
        }
    }

    for (int i = 0; i < kMaxMixerTracks; ++i) mixer_.track(i).solo = savedSolo[i];
    return exportedCount;
}

void SoundroomApp::handleTypingPianoInput() {
    if (!typingPianoEnabled_ || ImGui::GetIO().WantTextInput || ImGui::GetIO().KeyCtrl) return;
    static constexpr ImGuiKey kKeys[16] = {
        ImGuiKey_Z, ImGuiKey_S, ImGuiKey_X, ImGuiKey_D, ImGuiKey_C, ImGuiKey_V,
        ImGuiKey_G, ImGuiKey_B, ImGuiKey_H, ImGuiKey_N, ImGuiKey_J, ImGuiKey_M,
        ImGuiKey_Q, ImGuiKey_2, ImGuiKey_W, ImGuiKey_3
    };
    for (size_t i = 0; i < 16; ++i) {
        const bool down = ImGui::IsKeyDown(kKeys[i]);
        const int note = (typingOctave_ + 1) * 12 + static_cast<int>(i);
        if (down && !typingKeyHeld_[i]) {
            typingKeyHeld_[i] = true;
            engine_.pushLiveMidi({MidiType::NoteOn, selectedChannel_, note, 0.88f, 0.0f, 0.0f, false, 0});
        } else if (!down && typingKeyHeld_[i]) {
            typingKeyHeld_[i] = false;
            engine_.pushLiveMidi({MidiType::NoteOff, selectedChannel_, note, 0.0f, 0.0f, 0.0f, false, 0});
        }
    }
}

void SoundroomApp::renderFrame() {
    if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Space)) {
        auto tr = engine_.getTransportSnapshot();
        engine_.setPlaying(!tr.playing);
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (sequencer_.undo()) syncHostWithSequencer();
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (sequencer_.redo()) syncHostWithSequencer();
    }
    handleTypingPianoInput();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);

    const ImGuiWindowFlags rootFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::Begin("##PrGtSoundroomRoot", nullptr, rootFlags);
    ImGui::PopStyleVar();

    renderTopBar();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float gap = 8.0f;
    const float topRowH = avail.y * 0.54f;
    const float bottomRowH = (std::max)(200.0f, avail.y - topRowH - gap);
    const float leftVaultW = (std::max)(210.0f, avail.x * 0.175f);
    const float timelineW = (std::max)(400.0f, avail.x - leftVaultW - gap);
    const float bottomLeftW = avail.x * 0.50f;
    const float bottomRightW = (std::max)(340.0f, avail.x - bottomLeftW - gap);

    renderAssetVault(leftVaultW, topRowH);
    ImGui::SameLine(0.0f, gap);
    renderStageTimeline(timelineW, topRowH);

    ImGui::Dummy(ImVec2(0.0f, 2.0f));

    renderBottomLeftTabs(bottomLeftW, bottomRowH);
    ImGui::SameLine(0.0f, gap);
    renderConsoleDeck(bottomRightW, bottomRowH);

    renderModalsAndPopups();
    ImGui::End();

    if (showEdisonWindow_) renderEdisonWindow();
    if (showAnalyzerWindow_) renderAnalyzerWindow();
    if (showInstrumentEditor_) renderInstrumentInspectorPopup();
    if (showCopilotWindow_) renderCopilotWindow();
}

void SoundroomApp::renderTopBar() {
    auto transport = engine_.getTransportSnapshot();
    auto metrics = engine_.getMetrics();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.075f, 0.092f, 0.128f, 1.0f));
    ImGui::BeginChild("##TopTransportBar", ImVec2(0.0f, 44.0f), true, ImGuiWindowFlags_NoScrollbar);

    ImGui::SetCursorPosY(9.0f);
    if (ImGui::Button("File")) ImGui::OpenPopup("##MenuFile");
    if (ImGui::BeginPopup("##MenuFile")) {
        if (ImGui::MenuItem("New Empty Project")) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            sequencer_.clearProject(); syncHostWithSequencer();
            statusBanner_ = "Created new project";
        }
        if (ImGui::MenuItem("Reload Obsidian Demo")) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            sequencer_.loadDemoProject(); syncHostWithSequencer();
            engine_.setBpm(sequencer_.state().bpm);
            statusBanner_ = "Loaded demo session";
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save Project (.prgt)")) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            statusBanner_ = sequencer_.saveProject(projectPathBuf_) ? "Saved session.prgt" : "Save failed";
        }
        if (ImGui::MenuItem("Load Project (.prgt)")) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            if (sequencer_.loadProject(projectPathBuf_)) {
                syncHostWithSequencer(); engine_.setBpm(sequencer_.state().bpm);
                statusBanner_ = "Loaded session.prgt";
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Export Selected Channel to MIDI (.mid)")) {
            std::vector<SmfNote> smf;
            auto tr = engine_.getTransportSnapshot();
            if (tr.activePatternIndex < static_cast<int>(sequencer_.state().patterns.size()) &&
                selectedChannel_ < static_cast<int>(sequencer_.state().patterns[tr.activePatternIndex].pianoRollNotes.size())) {
                for (const auto& n : sequencer_.state().patterns[tr.activePatternIndex].pianoRollNotes[selectedChannel_]) {
                    smf.push_back({n.startTick, n.durationTicks, n.pitch, n.velocity});
                }
            }
            statusBanner_ = MidiEngine::exportMidiFile(midiFilePathBuf_, smf, tr.bpm) ? "Exported pattern.mid" : "MIDI export failed";
        }
        if (ImGui::MenuItem("Import MIDI (.mid) into Selected Channel")) {
            std::vector<SmfNote> smf; double bpm = 0.0;
            if (MidiEngine::importMidiFile(midiFilePathBuf_, smf, &bpm)) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                auto tr = engine_.getTransportSnapshot();
                if (bpm > 20.0) { engine_.setBpm(bpm); sequencer_.state().bpm = bpm; }
                for (const auto& n : smf) {
                    sequencer_.addNote(tr.activePatternIndex, selectedChannel_, n.startTick, n.durationTicks, n.pitch, n.velocity);
                }
                statusBanner_ = "Imported " + std::to_string(smf.size()) + " MIDI notes";
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Export Mixdown WAV & Multi-Stems...")) showExportPopup_ = true;
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    if (ImGui::Button("Edit")) ImGui::OpenPopup("##MenuEdit");
    if (ImGui::BeginPopup("##MenuEdit")) {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, sequencer_.canUndo())) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            sequencer_.undo(); syncHostWithSequencer();
        }
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, sequencer_.canRedo())) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            sequencer_.redo(); syncHostWithSequencer();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Typing Keyboard to Piano (Z..M / Q..P)", nullptr, typingPianoEnabled_)) {
            typingPianoEnabled_ = !typingPianoEnabled_;
        }
        if (ImGui::MenuItem("Add New Motif Pattern")) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            int idx = sequencer_.addPattern("Motif " + std::to_string(sequencer_.state().patterns.size() + 1));
            engine_.setActivePattern(idx);
        }
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    if (ImGui::Button("Audio")) ImGui::OpenPopup("##MenuAudio");
    if (ImGui::BeginPopup("##MenuAudio")) {
        ImGui::Text("Active Backend: %s", metrics.backendName.c_str());
        ImGui::Text("Sample Rate: %.0f Hz | Buffer: %u | DSP: %.1f%%",
                    metrics.sampleRate, metrics.bufferFrames, metrics.cpuLoadPercent);
        ImGui::Separator();
        if (ImGui::MenuItem("Metronome Click Track", nullptr, transport.metronomeEnabled)) {
            engine_.setMetronome(!transport.metronomeEnabled, transport.metronomeVolume);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("WASAPI Exclusive Mode", nullptr, metrics.activeMode == AudioBackendMode::WasapiExclusive)) {
            engine_.switchBackend(AudioBackendMode::WasapiExclusive);
        }
        if (ImGui::MenuItem("WASAPI Shared Mode", nullptr, metrics.activeMode == AudioBackendMode::WasapiShared)) {
            engine_.switchBackend(AudioBackendMode::WasapiShared);
        }
        if (ImGui::BeginMenu("ASIO Drivers")) {
            if (ImGui::MenuItem("Refresh ASIO Drivers")) asioDrivers_ = AsioBackend::enumerateDrivers();
            ImGui::Separator();
            if (asioDrivers_.empty()) ImGui::TextDisabled("(No Windows ASIO drivers registered)");
            for (const auto& drv : asioDrivers_) {
                if (ImGui::MenuItem(drv.name.c_str())) engine_.switchBackend(AudioBackendMode::Asio, drv.clsid);
            }
            if (metrics.activeMode == AudioBackendMode::Asio) {
                ImGui::Separator();
                if (ImGui::MenuItem("Open ASIO Control Panel")) engine_.asio().openControlPanel();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Hardware MIDI Input")) {
            if (ImGui::MenuItem("Rescan MIDI Controllers")) midiDevices_ = MidiEngine::enumerateInputDevices();
            if (engine_.midi().isDeviceOpen() && ImGui::MenuItem("Disconnect Active MIDI Input")) {
                engine_.midi().closeInputDevice();
            }
            ImGui::Separator();
            if (midiDevices_.empty()) ImGui::TextDisabled("(No MIDI controllers detected)");
            for (const auto& dev : midiDevices_) {
                if (ImGui::MenuItem(dev.name.c_str(), nullptr,
                                    engine_.midi().isDeviceOpen() && engine_.midi().activeDeviceName() == dev.name)) {
                    engine_.midi().openInputDevice(dev.id, [this](const MidiEvent& ev) {
                        MidiEvent routed = ev;
                        routed.channelIndex = selectedChannel_;
                        engine_.pushLiveMidi(routed);
                    });
                }
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Open PrGt Edison Recorder", nullptr, showEdisonWindow_)) showEdisonWindow_ = !showEdisonWindow_;
        if (ImGui::MenuItem("Open PrGt Wave Candy Analyzer (FFT/LUFS)", nullptr, showAnalyzerWindow_)) showAnalyzerWindow_ = !showAnalyzerWindow_;
        if (ImGui::MenuItem("Open PrGt Copilot Assistant", nullptr, showCopilotWindow_)) showCopilotWindow_ = !showCopilotWindow_;
        if (ImGui::MenuItem("Recover Last 30s from Audio Logger -> Timeline")) {
            std::vector<float> l, r;
            if (engine_.audioLogger().extractLastSeconds(30.0, l, r) > 0) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                sequencer_.addRecordedAudioClip(1, engine_.getTransportSnapshot().currentTick, l, r,
                                                engine_.audioLogger().sampleRate(), "Audio Logger 30s", selectedMixerTrack_);
            }
        }
        if (ImGui::MenuItem("Rescan Windows VST3 Folder")) {
            auto found = host_.scanVst3Directory();
            statusBanner_ = "VST3 scan: " + std::to_string(found.size()) + " found";
        }
        if (ImGui::MenuItem("Panic / All Notes Off")) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            host_.allNotesOff();
        }
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    if (ImGui::Button("View")) ImGui::OpenPopup("##MenuView");
    if (ImGui::BeginPopup("##MenuView")) {
        if (ImGui::MenuItem("Instrument Bay & Pulse Grid")) activeBottomTab_ = 0;
        if (ImGui::MenuItem("Note Canvas (Piano Roll)")) activeBottomTab_ = 1;
        if (ImGui::MenuItem("Console Deck (Mixer FX)")) activeBottomTab_ = 2;
        if (ImGui::MenuItem("Signal Loom (Modular Patcher)")) activeBottomTab_ = 3;
        ImGui::Separator();
        if (ImGui::MenuItem("PrGt Edison Waveform Recorder", nullptr, showEdisonWindow_)) showEdisonWindow_ = !showEdisonWindow_;
        if (ImGui::MenuItem("PrGt Wave Candy (FFT / LUFS / Scope)", nullptr, showAnalyzerWindow_)) showAnalyzerWindow_ = !showAnalyzerWindow_;
        if (ImGui::MenuItem("Channel Instrument Inspector", nullptr, showInstrumentEditor_)) showInstrumentEditor_ = !showInstrumentEditor_;
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    if (ImGui::Button("Help")) ImGui::OpenPopup("##MenuHelp");
    if (ImGui::BeginPopup("##MenuHelp")) {
        ImGui::Text("PrGt Soundroom v3.0.0 — Studio Apex Edition");
        ImGui::TextDisabled("15 Native Synths | 25 Native FX | Copilot | Stem Splitter | VST3 COM Host | ASIO + WASAPI Exclusive");
        ImGui::Separator();
        ImGui::Text("Typing Piano: Z..M / Q..P | Space: Play/Stop | Ctrl+Z/Y: Undo/Redo");
        ImGui::Text("Timeline: Drag clips | Right edge: Resize | Shift+Click: Slice");
        ImGui::Text("Automation: Drag nodes | Dbl-Click: Add node | Wheel: Curve tension");
        ImGui::EndPopup();
    }

    // Center Transport Cluster
    ImGui::SameLine(0.0f, 24.0f);
    if (transport.playing) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.58f, 0.34f, 1.0f));
    if (ImGui::Button(transport.playing ? "|| Pause" : "> Play", ImVec2(66.0f, 26.0f))) {
        engine_.setPlaying(!transport.playing);
    }
    if (transport.playing) ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button("[] Stop", ImVec2(60.0f, 26.0f))) {
        engine_.stopAndRewind();
        std::lock_guard<std::mutex> lock(stateMutex_);
        host_.allNotesOff();
    }

    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, transport.recording
        ? ImVec4(0.98f, 0.20f, 0.18f, 1.0f) : ImVec4(0.84f, 0.28f, 0.24f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.95f, 0.34f, 0.28f, 1.0f));
    if (ImGui::Button("o Record", ImVec2(72.0f, 26.0f))) {
        const bool nextRec = !transport.recording;
        engine_.setRecording(nextRec);
        if (nextRec) showEdisonWindow_ = true;
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine(0.0f, 4.0f);
    if (transport.looping) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.31f, 0.42f, 1.0f));
    if (ImGui::Button("Loop", ImVec2(48.0f, 26.0f))) engine_.setLooping(!transport.looping);
    if (transport.looping) ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 6.0f);
    const bool isSong = (transport.mode == PlaybackMode::Song);
    ImGui::PushStyleColor(ImGuiCol_Button, isSong ? ImVec4(0.0f, 0.56f, 0.64f, 1.0f) : ImVec4(0.82f, 0.52f, 0.10f, 1.0f));
    if (ImGui::Button(isSong ? "SONG" : "PAT", ImVec2(48.0f, 26.0f))) {
        engine_.setMode(isSong ? PlaybackMode::Pattern : PlaybackMode::Song);
    }
    ImGui::PopStyleColor();

    // Digital Amber LCD Display
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.045f, 0.055f, 0.078f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.69f, 0.18f, 1.0f));
    float bpmFloat = static_cast<float>(transport.bpm);
    ImGui::SetNextItemWidth(92.0f);
    if (ImGui::DragFloat("##BpmLcd", &bpmFloat, 0.25f, 40.0f, 300.0f, "%.2f BPM")) {
        engine_.setBpm(bpmFloat);
        sequencer_.state().bpm = bpmFloat;
    }

    ImGui::SameLine(0.0f, 6.0f);
    const int totalBeats = static_cast<int>(transport.currentTick / kPpq);
    const int bar = (totalBeats / 4) + 1;
    const int beat = (totalBeats % 4) + 1;
    const int tick = static_cast<int>(std::fmod(transport.currentTick, static_cast<double>(kPpq)));
    char timeStr[32];
    std::snprintf(timeStr, sizeof(timeStr), "%03d:%02d:%03d", bar, beat, tick);
    if (ImGui::Button(timeStr, ImVec2(88.0f, 26.0f))) showAnalyzerWindow_ = !showAnalyzerWindow_;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to toggle PrGt Wave Candy Analyzer");
    ImGui::PopStyleColor(2);

    // Clickable WASAPI / ASIO Status Pill Badge
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.11f, 0.13f, 0.17f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.68f, 0.24f, 1.0f));
    if (ImGui::Button(metrics.backendName.c_str(), ImVec2(175.0f, 26.0f))) {
        ImGui::OpenPopup("##QuickBackendSwitch");
    }
    ImGui::PopStyleColor(2);
    if (ImGui::BeginPopup("##QuickBackendSwitch")) {
        if (ImGui::MenuItem("WASAPI Exclusive (Low Latency)")) engine_.switchBackend(AudioBackendMode::WasapiExclusive);
        if (ImGui::MenuItem("WASAPI Shared (Desktop Mix)")) engine_.switchBackend(AudioBackendMode::WasapiShared);
        for (const auto& drv : asioDrivers_) {
            if (ImGui::MenuItem(("ASIO: " + drv.name).c_str())) engine_.switchBackend(AudioBackendMode::Asio, drv.clsid);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Toggle Metronome Click", nullptr, transport.metronomeEnabled)) {
            engine_.setMetronome(!transport.metronomeEnabled, transport.metronomeVolume);
        }
        ImGui::EndPopup();
    }

    // Master Horizontal Segmented LED Meter
    const float meterWidth = 148.0f;
    const float rightX = ImGui::GetWindowWidth() - meterWidth - 52.0f;
    if (rightX > ImGui::GetCursorPosX() + 10.0f) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(rightX);
        ImGui::BeginGroup();
        ImGui::SetCursorPosY(6.0f);
        ImGui::TextColored(ImVec4(0.75f, 0.80f, 0.88f, 1.0f), "dB");
        ImGui::SetCursorPosY(21.0f);
        ImGui::TextColored(ImVec4(0.75f, 0.80f, 0.88f, 1.0f), "Stereo");
        ImGui::EndGroup();

        ImGui::SameLine(0.0f, 6.0f);
        const ImVec2 mPos = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawHorizontalLedMeter(dl, ImVec2(mPos.x, mPos.y + 4.0f), ImVec2(meterWidth, 8.0f), metrics.masterPeakL, 18);
        DrawHorizontalLedMeter(dl, ImVec2(mPos.x, mPos.y + 16.0f), ImVec2(meterWidth, 8.0f), metrics.masterPeakR, 18);
        ImGui::Dummy(ImVec2(meterWidth, 26.0f));
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void SoundroomApp::renderAssetVault(float width, float height) {
    ImGui::BeginChild("##AssetVault", ImVec2(width, height), true);
    ImGui::TextColored(ImVec4(0.92f, 0.94f, 0.98f, 1.0f), "Asset Vault");
    ImGui::Separator();

    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##VaultSearch", "Search samples, plugins...", searchBuf_, sizeof(searchBuf_));
    ImGui::Spacing();

    if (ImGui::TreeNodeEx("Samples", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& s : listPresetsForInstrument("PrGt Sampler")) {
            if (!matchesFilter(s, searchBuf_)) continue;
            if (ImGui::Selectable(s.c_str())) {
                engine_.pushLiveMidi({MidiType::NoteOn, 0, 60, 0.9f, 0.0f, 0.0f, false, 0});
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                int trk = static_cast<int>(sequencer_.state().channels.size()) + 1;
                int ch = sequencer_.addChannel(s, "PrGt Sampler", s, trk, false, 0xFFF5A623);
                host_.setChannelInstrument(static_cast<size_t>(ch), "PrGt Sampler", s);
                selectedChannel_ = ch;
            }
        }
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("VST3 Plugins", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto& vstList = host_.discoveredVst3();
        if (vstList.empty()) {
            ImGui::TextDisabled("(Audio > Rescan VST3)");
        } else {
            for (const auto& v : vstList) {
                if (!matchesFilter(v.name, searchBuf_)) continue;
                ImGui::Selectable(v.name.c_str());
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    std::string err;
                    auto inst = host_.loadVst3Instrument(v.path, &err);
                    if (inst) {
                        std::lock_guard<std::mutex> lock(stateMutex_);
                        int trk = static_cast<int>(sequencer_.state().channels.size()) + 1;
                        int ch = sequencer_.addChannel(v.name, "VST3", v.path, trk, true, 0xFF00D4E8);
                        host_.setChannelInstrumentInstance(static_cast<size_t>(ch), std::move(inst));
                        selectedChannel_ = ch;
                        if (auto* p = host_.getChannelInstrument(static_cast<size_t>(ch))) p->openNativeEditor(mainHwnd_);
                        statusBanner_ = "Loaded VST3 Synth: " + v.name;
                    } else statusBanner_ = "VST3 load failed: " + err;
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Load as Mixer FX on Selected Track")) {
                        std::string err;
                        auto fx = host_.loadVst3Effect(v.path, &err);
                        if (fx) {
                            std::lock_guard<std::mutex> lock(stateMutex_);
                            fx->openNativeEditor(mainHwnd_);
                            mixer_.setEffectInstance(selectedMixerTrack_, selectedFxSlot_, std::move(fx));
                            statusBanner_ = "Loaded VST3 FX: " + v.name;
                        } else statusBanner_ = "VST3 FX error: " + err;
                    }
                    ImGui::EndPopup();
                }
            }
        }
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Synths", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& inst : listBuiltInInstruments()) {
            if (!matchesFilter(inst, searchBuf_)) continue;
            if (ImGui::Selectable(inst.c_str())) {
                engine_.pushLiveMidi({MidiType::NoteOn, selectedChannel_, 60, 0.85f, 0.0f, 0.0f, false, 0});
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                auto presets = listPresetsForInstrument(inst);
                const std::string defPreset = presets.empty() ? "Default" : presets.front();
                int trk = static_cast<int>(sequencer_.state().channels.size()) + 1;
                int ch = sequencer_.addChannel(inst, inst, defPreset, trk, true, 0xFF00D4E8);
                host_.setChannelInstrument(static_cast<size_t>(ch), inst, defPreset);
                selectedChannel_ = ch;
                showInstrumentEditor_ = true;
            }
        }
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Presets", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& fx : listBuiltInEffects()) {
            if (!matchesFilter(fx, searchBuf_)) continue;
            if (ImGui::Selectable(fx.c_str())) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                mixer_.setEffect(selectedMixerTrack_, selectedFxSlot_, fx);
                activeBottomTab_ = 2;
            }
        }
        ImGui::TreePop();
    }

    ImGui::EndChild();
}

void SoundroomApp::renderStageTimeline(float width, float height) {
    ImGui::BeginChild("##StageTimeline", ImVec2(width, height), true, ImGuiWindowFlags_NoScrollbar);

    ImGui::TextColored(ImVec4(0.92f, 0.94f, 0.98f, 1.0f), "Stage Timeline");
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::SetNextItemWidth(74.0f);
    ImGui::SliderFloat("##Zoom", &timelineZoom_, 0.010f, 0.060f, "Zoom");
    ImGui::SameLine(0.0f, 6.0f);
    if (razorToolActive_) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.92f, 0.42f, 0.20f, 1.0f));
    if (ImGui::SmallButton(razorToolActive_ ? "Razor: ON" : "Razor")) razorToolActive_ = !razorToolActive_;
    if (razorToolActive_) ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::Checkbox("Snap", &snapToBeat_);
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::SmallButton("+ Motif")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        auto tr = engine_.getTransportSnapshot();
        sequencer_.addPlaylistClip(ClipType::MotifClip, 0, tr.activePatternIndex,
                                   tr.currentTick, static_cast<double>(kPpq) * 4.0, "Motif Clip");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("+ Auto")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sequencer_.addAutomationClip(3, selectedMixerTrack_, "Cutoff", 0.0, static_cast<double>(kPpq) * 16.0);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Edison")) showEdisonWindow_ = !showEdisonWindow_;
    ImGui::SameLine();
    if (ImGui::SmallButton("FFT")) showAnalyzerWindow_ = !showAnalyzerWindow_;
    ImGui::SameLine();
    if (ImGui::SmallButton("Copilot")) showCopilotWindow_ = !showCopilotWindow_;
    ImGui::Separator();

    const float headerW = 148.0f, rulerH = 24.0f, rowH = 44.0f;
    const ImVec2 canvasAvail = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(origin, ImVec2(origin.x + canvasAvail.x, origin.y + canvasAvail.y), Palette::BgDeep);

    const float gridX0 = origin.x + headerW;
    const float gridW = (std::max)(100.0f, canvasAvail.x - headerW);
    dl->AddRectFilled(ImVec2(gridX0, origin.y), ImVec2(gridX0 + gridW, origin.y + rulerH), Palette::BgPanelHeader);

    const double ticksPerBeat = static_cast<double>(kPpq);
    for (int b = 0; b <= 120; ++b) {
        const float x = gridX0 + static_cast<float>(b * ticksPerBeat * 0.5) * timelineZoom_;
        if (x > gridX0 + gridW) break;
        const bool major = (b % 10 == 0);
        dl->AddLine(ImVec2(x, origin.y + (major ? 4.0f : 14.0f)), ImVec2(x, origin.y + rulerH),
                    major ? IM_COL32(130, 145, 170, 220) : IM_COL32(60, 70, 88, 160));
        dl->AddLine(ImVec2(x, origin.y + rulerH), ImVec2(x, origin.y + canvasAvail.y),
                    major ? IM_COL32(55, 65, 84, 160) : IM_COL32(34, 41, 56, 120));
        if (major && b > 0) {
            char num[16]; std::snprintf(num, sizeof(num), "%d", b);
            dl->AddText(ImVec2(x + 3.0f, origin.y + 4.0f), Palette::TextMuted, num);
        }
    }

    auto& state = sequencer_.state();
    const int visibleTracks = (std::min)(static_cast<int>(state.playlistTracks.size()),
                                         static_cast<int>((canvasAvail.y - rulerH) / rowH));
    for (int t = 0; t < visibleTracks; ++t) {
        auto& trk = state.playlistTracks[t];
        const float y0 = origin.y + rulerH + static_cast<float>(t) * rowH;
        const float y1 = y0 + rowH;
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(gridX0 - 2.0f, y1 - 1.0f), Palette::BgPanel);
        dl->AddRectFilled(ImVec2(origin.x, y0 + 1.0f), ImVec2(origin.x + 4.0f, y1 - 2.0f), trk.accentRgba);
        dl->AddText(ImVec2(origin.x + 14.0f, y0 + 14.0f),
                    trk.muted ? Palette::TextMuted : Palette::TextPrimary, trk.name.c_str());
        dl->AddCircleFilled(ImVec2(gridX0 - 18.0f, y0 + rowH * 0.5f), 4.5f,
                            trk.muted ? IM_COL32(70, 78, 92, 255) : trk.accentRgba);
        dl->AddLine(ImVec2(gridX0, y1 - 1.0f), ImVec2(gridX0 + gridW, y1 - 1.0f), IM_COL32(38, 46, 62, 200));

        ImGui::SetCursorScreenPos(ImVec2(origin.x, y0));
        ImGui::PushID(1000 + t);
        if (ImGui::InvisibleButton("##trkHdr", ImVec2(headerW - 2.0f, rowH - 1.0f))) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            trk.muted = !trk.muted;
        }
        ImGui::PopID();
    }

    uint64_t clipToDelete = 0, clipToSlice = 0;
    double sliceAtTick = 0.0;

    // Automation Clips with Spline Curves & Draggable Nodes
    for (auto& clip : state.playlistClips) {
        if (clip.type != ClipType::AutomationClip) continue;
        if (clip.trackIndex < 0 || clip.trackIndex >= visibleTracks) continue;
        const float y0 = origin.y + rulerH + static_cast<float>(clip.trackIndex) * rowH + 3.0f;
        const float y1 = y0 + rowH - 6.0f;
        const float x0 = gridX0 + static_cast<float>(clip.startTick) * timelineZoom_;
        const float x1 = x0 + static_cast<float>(clip.lengthTicks) * timelineZoom_;

        if (clip.automationPoints.size() >= 2) {
            constexpr int kSubDivs = 12;
            for (size_t i = 0; i + 1 < clip.automationPoints.size(); ++i) {
                const auto& a = clip.automationPoints[i];
                const auto& b = clip.automationPoints[i + 1];
                for (int s = 0; s < kSubDivs; ++s) {
                    const double tA = a.tickOffset + (b.tickOffset - a.tickOffset) * (static_cast<double>(s) / kSubDivs);
                    const double tB = a.tickOffset + (b.tickOffset - a.tickOffset) * (static_cast<double>(s + 1) / kSubDivs);
                    const float ax = x0 + static_cast<float>(tA) * timelineZoom_;
                    const float ay = y1 - sequencer_.evaluateAutomation(clip, tA) * (y1 - y0);
                    const float bx = x0 + static_cast<float>(tB) * timelineZoom_;
                    const float by = y1 - sequencer_.evaluateAutomation(clip, tB) * (y1 - y0);
                    const ImVec2 quad[4] = {{ax, ay}, {bx, by}, {bx, y1}, {ax, y1}};
                    dl->AddConvexPolyFilled(quad, 4, IM_COL32(245, 166, 35, 50));
                    dl->AddLine(ImVec2(ax, ay), ImVec2(bx, by), Palette::AmberBright, 2.0f);
                }
            }
            for (size_t i = 0; i < clip.automationPoints.size(); ++i) {
                const auto& pt = clip.automationPoints[i];
                const float px = x0 + static_cast<float>(pt.tickOffset) * timelineZoom_;
                const float py = y1 - pt.value * (y1 - y0);
                const bool isDragged = (draggingAutoClipId_ == clip.id && draggingAutoPointIdx_ == static_cast<int>(i));

                ImGui::SetCursorScreenPos(ImVec2(px - 6.0f, py - 6.0f));
                ImGui::PushID(static_cast<int>(clip.id * 100 + i));
                ImGui::InvisibleButton("##autoPt", ImVec2(12.0f, 12.0f));
                const bool hov = ImGui::IsItemHovered();
                if (ImGui::IsItemActivated()) {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    sequencer_.pushUndoState();
                    draggingAutoClipId_ = clip.id;
                    draggingAutoPointIdx_ = static_cast<int>(i);
                }
                if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    sequencer_.setAutomationTension(clip.id, i, pt.tension + ImGui::GetIO().MouseWheel * 0.12f);
                }
                if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    sequencer_.removeAutomationPoint(clip.id, i);
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
                dl->AddCircleFilled(ImVec2(px, py), (hov || isDragged) ? 5.0f : 3.5f,
                                    (hov || isDragged) ? IM_COL32(255, 230, 140, 255) : Palette::AmberBright);
                dl->AddCircle(ImVec2(px, py), (hov || isDragged) ? 5.5f : 4.0f, Palette::BgDeep, 12, 1.2f);
            }
        }
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && mp.x >= x0 && mp.x <= x1 && mp.y >= y0 && mp.y <= y1) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            sequencer_.addAutomationPoint(clip.id, static_cast<double>((mp.x - x0) / timelineZoom_),
                                          clampf(1.0f - (mp.y - y0) / (std::max)(1.0f, y1 - y0), 0.0f, 1.0f), 0.0f);
        }
    }

    if (draggingAutoClipId_ != 0 && draggingAutoPointIdx_ >= 0) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (auto* c = sequencer_.findClip(draggingAutoClipId_)) {
                const float y0 = origin.y + rulerH + static_cast<float>(c->trackIndex) * rowH + 3.0f;
                const float y1 = y0 + rowH - 6.0f;
                const float x0 = gridX0 + static_cast<float>(c->startTick) * timelineZoom_;
                const ImVec2 mp = ImGui::GetIO().MousePos;
                std::lock_guard<std::mutex> lock(stateMutex_);
                sequencer_.moveAutomationPoint(draggingAutoClipId_, static_cast<size_t>(draggingAutoPointIdx_),
                                               static_cast<double>((mp.x - x0) / timelineZoom_),
                                               clampf(1.0f - (mp.y - y0) / (std::max)(1.0f, y1 - y0), 0.0f, 1.0f));
            }
        } else { draggingAutoClipId_ = 0; draggingAutoPointIdx_ = -1; }
    }

    // Motif / AudioWaveform / MIDI Clips
    for (auto& clip : state.playlistClips) {
        if (clip.type == ClipType::AutomationClip) continue;
        if (clip.trackIndex < 0 || clip.trackIndex >= visibleTracks) continue;
        const float y0 = origin.y + rulerH + static_cast<float>(clip.trackIndex) * rowH + 3.0f;
        const float y1 = y0 + rowH - 6.0f;
        const float x0 = gridX0 + static_cast<float>(clip.startTick) * timelineZoom_;
        const float clipW = (std::max)(26.0f, static_cast<float>(clip.lengthTicks) * timelineZoom_);
        const float x1 = x0 + clipW;

        ImU32 fillCol = IM_COL32(232, 106, 66, 95), borderCol = Palette::CoralClip, waveCol = IM_COL32(255, 180, 140, 220);
        if (clip.type == ClipType::AudioWaveform) {
            fillCol = IM_COL32(0, 212, 232, 95); borderCol = Palette::CyanBright; waveCol = Palette::CyanBright;
        } else if (clip.type == ClipType::MidiClip) {
            fillCol = IM_COL32(28, 197, 183, 88); borderCol = Palette::TealClip; waveCol = IM_COL32(120, 250, 235, 220);
        }

        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fillCol, 5.0f);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), (draggingClipId_ == clip.id) ? Palette::AmberBright : borderCol, 5.0f, 0, 1.5f);
        dl->AddText(ImVec2(x0 + 6.0f, y0 + 2.0f), Palette::TextPrimary, clip.label.c_str());

        const float midY = y0 + (y1 - y0) * 0.64f, ampMax = (y1 - y0) * 0.30f;
        if (clip.type == ClipType::MidiClip) {
            for (int k = 0; k < 8; ++k) {
                const float nx0 = x0 + 6.0f + static_cast<float>(k) * ((clipW - 12.0f) / 8.0f);
                const float ny = y0 + 18.0f + static_cast<float>((k * 5) % 14);
                dl->AddRectFilled(ImVec2(nx0, ny), ImVec2(nx0 + 10.0f, ny + 3.0f), waveCol, 1.0f);
            }
        } else if (!clip.waveformPreview.empty()) {
            const int samples = static_cast<int>(clip.waveformPreview.size());
            const float stepX = (clipW - 8.0f) / static_cast<float>(samples);
            for (int i = 0; i < samples; ++i) {
                const float sx = x0 + 4.0f + static_cast<float>(i) * stepX;
                const float h = clip.waveformPreview[i] * ampMax;
                dl->AddLine(ImVec2(sx, midY - h), ImVec2(sx, midY + h), waveCol, 1.3f);
            }
        }
        dl->AddLine(ImVec2(x1 - 4.0f, y0 + 8.0f), ImVec2(x1 - 4.0f, y1 - 8.0f), IM_COL32(255, 255, 255, 95), 1.5f);

        ImGui::SetCursorScreenPos(ImVec2(x0, y0));
        ImGui::PushID(static_cast<int>(50000 + clip.id));
        ImGui::InvisibleButton("##clipHit", ImVec2(clipW, y1 - y0));
        const ImVec2 mp = ImGui::GetIO().MousePos;
        const bool onRightEdge = (mp.x >= x1 - 9.0f);
        if (ImGui::IsItemHovered()) {
            if (razorToolActive_ || ImGui::GetIO().KeyShift) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            else if (onRightEdge) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            if (razorToolActive_ || ImGui::GetIO().KeyShift) {
                clipToSlice = clip.id;
                sliceAtTick = static_cast<double>((mp.x - gridX0) / timelineZoom_);
                if (snapToBeat_ && !ImGui::GetIO().KeyAlt) sliceAtTick = std::round(sliceAtTick / ticksPerBeat) * ticksPerBeat;
            } else {
                std::lock_guard<std::mutex> lock(stateMutex_);
                sequencer_.pushUndoState();
                draggingClipId_ = clip.id;
                resizingClip_ = onRightEdge;
                dragStartOffsetTicks_ = static_cast<double>((mp.x - gridX0) / timelineZoom_) - clip.startTick;
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) clipToDelete = clip.id;
        ImGui::PopID();
    }

    if (draggingClipId_ != 0) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const double mouseTick = (std::max)(0.0, static_cast<double>((mp.x - gridX0) / timelineZoom_));
            const bool doSnap = snapToBeat_ && !ImGui::GetIO().KeyAlt;
            std::lock_guard<std::mutex> lock(stateMutex_);
            if (auto* c = sequencer_.findClip(draggingClipId_)) {
                if (resizingClip_) {
                    double newLen = mouseTick - c->startTick;
                    if (doSnap) newLen = (std::max)(ticksPerBeat * 0.5, std::round(newLen / (ticksPerBeat * 0.5)) * (ticksPerBeat * 0.5));
                    sequencer_.resizePlaylistClip(draggingClipId_, newLen);
                } else {
                    double newStart = (std::max)(0.0, mouseTick - dragStartOffsetTicks_);
                    if (doSnap) newStart = std::round(newStart / ticksPerBeat) * ticksPerBeat;
                    const int newTrk = (std::max)(0, (std::min)(visibleTracks - 1, static_cast<int>((mp.y - (origin.y + rulerH)) / rowH)));
                    sequencer_.movePlaylistClip(draggingClipId_, newTrk, newStart);
                }
            }
        } else { draggingClipId_ = 0; resizingClip_ = false; }
    }

    if (clipToSlice != 0) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.slicePlaylistClip(clipToSlice, sliceAtTick); }
    if (clipToDelete != 0) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.removePlaylistClip(clipToDelete); }

    ImGui::SetCursorScreenPos(ImVec2(gridX0, origin.y));
    ImGui::InvisibleButton("##TimelineRulerScrub", ImVec2(gridW, rulerH));
    if (ImGui::IsItemActive()) {
        engine_.setCurrentTick(static_cast<double>((std::max)(0.0f, ImGui::GetIO().MousePos.x - gridX0) / timelineZoom_));
    }

    const auto tr = engine_.getTransportSnapshot();
    const double songLen = sequencer_.songLengthTicks();
    const double displayTick = (tr.mode == PlaybackMode::Song) ? std::fmod(tr.currentTick, songLen) : tr.currentTick;
    const float phX = gridX0 + static_cast<float>(displayTick) * timelineZoom_;
    if (phX >= gridX0 && phX <= gridX0 + gridW) {
        dl->AddLine(ImVec2(phX, origin.y + rulerH), ImVec2(phX, origin.y + canvasAvail.y), Palette::AmberBright, 1.8f);
        dl->AddTriangleFilled(ImVec2(phX - 6.0f, origin.y + 4.0f), ImVec2(phX + 6.0f, origin.y + 4.0f),
                              ImVec2(phX, origin.y + 18.0f), Palette::AmberBright);
        dl->AddCircleFilled(ImVec2(phX, origin.y + rulerH + rowH * 4.2f), 4.0f, Palette::AmberBright);
    }

    ImGui::EndChild();
}

void SoundroomApp::renderBottomLeftTabs(float width, float height) {
    ImGui::BeginChild("##BottomLeftDock", ImVec2(width, height), true);
    if (ImGui::BeginTabBar("##SoundroomWorkTabs")) {
        if (ImGui::BeginTabItem("Instrument Bay & Pulse Grid", nullptr,
                                activeBottomTab_ == 0 ? ImGuiTabItemFlags_SetSelected : 0)) {
            activeBottomTab_ = 0; renderPulseGridTab(); ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Note Canvas", nullptr,
                                activeBottomTab_ == 1 ? ImGuiTabItemFlags_SetSelected : 0)) {
            activeBottomTab_ = 1; renderNoteCanvasTab(); ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Console Deck (Mixer)", nullptr,
                                activeBottomTab_ == 2 ? ImGuiTabItemFlags_SetSelected : 0)) {
            activeBottomTab_ = 2; renderMixerInspectorTab(); ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Signal Loom", nullptr,
                                activeBottomTab_ == 3 ? ImGuiTabItemFlags_SetSelected : 0)) {
            activeBottomTab_ = 3; renderSignalLoomTab(); ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
}

void SoundroomApp::renderPulseGridTab() {
    auto tr = engine_.getTransportSnapshot();
    auto& state = sequencer_.state();
    if (state.patterns.empty()) return;
    const int patIdx = (std::max)(0, (std::min)(static_cast<int>(state.patterns.size()) - 1, tr.activePatternIndex));
    auto& pat = state.patterns[patIdx];

    ImGui::TextColored(ImVec4(0.82f, 0.86f, 0.94f, 1.0f), "Pulse Grid");
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::SetNextItemWidth(115.0f);
    if (ImGui::BeginCombo("##PatSel", pat.name.c_str())) {
        for (int i = 0; i < static_cast<int>(state.patterns.size()); ++i) {
            if (ImGui::Selectable(state.patterns[i].name.c_str(), i == patIdx)) engine_.setActivePattern(i);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("+ Synth")) showAddInstrumentPopup_ = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("Loop Starter")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sequencer_.generateGenreLoop(static_cast<GenrePreset>(selectedGenreIdx_));
        engine_.setBpm(sequencer_.state().bpm);
        engine_.setSwing(sequencer_.state().swing);
        selectedGenreIdx_ = (selectedGenreIdx_ + 1) % 7;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Synth UI")) {
        auto* inst = host_.getChannelInstrument(static_cast<size_t>(selectedChannel_));
        if (inst && inst->hasNativeEditor()) inst->openNativeEditor(mainHwnd_);
        else showInstrumentEditor_ = !showInstrumentEditor_;
    }
    ImGui::SameLine();
    float sw = tr.swing * 100.0f;
    ImGui::SetNextItemWidth(80.0f);
    if (ImGui::SliderFloat("##Swing", &sw, 0.0f, 45.0f, "Swing %.0f%%")) {
        engine_.setSwing(sw * 0.01f); state.swing = sw * 0.01f;
    }

    const int visibleSteps = (std::min)(16, pat.stepCount);
    const float labelColW = 104.0f, padGap = 4.0f, padH = 38.0f;
    const float availW = ImGui::GetContentRegionAvail().x;
    const float padW = (std::max)(20.0f, (availW - labelColW - padGap * static_cast<float>(visibleSteps)) / static_cast<float>(visibleSteps));

    const double stepTicks = static_cast<double>(kPpq) / 4.0;
    const int playingStep = tr.playing
        ? static_cast<int>(std::fmod(tr.currentTick, pat.lengthTicks()) / stepTicks) % visibleSteps : -1;

    ImGui::Dummy(ImVec2(labelColW - 4.0f, 14.0f));
    for (int s = 0; s < visibleSteps; ++s) {
        ImGui::SameLine(0.0f, padGap);
        ImVec2 p = ImGui::GetCursorScreenPos();
        char num[8]; std::snprintf(num, sizeof(num), "%d", s + 1);
        ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + padW * 0.34f, p.y),
                                            (s == playingStep) ? Palette::AmberBright : Palette::TextMuted, num);
        ImGui::Dummy(ImVec2(padW, 14.0f));
    }

    ImGui::BeginChild("##PulseGridScroll", ImVec2(0.0f, 0.0f), false);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (int chIdx = 0; chIdx < static_cast<int>(state.channels.size()); ++chIdx) {
        auto& ch = state.channels[chIdx];
        ImGui::PushID(chIdx);

        const bool isSel = (chIdx == selectedChannel_);
        ImGui::PushStyleColor(ImGuiCol_Button, isSel ? ImVec4(0.19f, 0.24f, 0.33f, 1.0f) : ImVec4(0.11f, 0.14f, 0.19f, 1.0f));
        if (ImGui::Button(ch.name.c_str(), ImVec2(labelColW - 6.0f, padH))) {
            selectedChannel_ = chIdx;
            selectedMixerTrack_ = ch.mixerTrack;
            engine_.pushLiveMidi({MidiType::NoteOn, chIdx, ch.baseNote, 0.90f, 0.0f, 0.0f, false, 0});
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            selectedChannel_ = chIdx;
            auto* inst = host_.getChannelInstrument(static_cast<size_t>(chIdx));
            if (inst && inst->hasNativeEditor()) inst->openNativeEditor(mainHwnd_);
            else showInstrumentEditor_ = true;
        }
        ImGui::PopStyleColor();

        for (int s = 0; s < visibleSteps; ++s) {
            ImGui::SameLine(0.0f, padGap);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + padW, p0.y + padH);
            auto& cell = pat.steps[chIdx][s];

            ImGui::PushID(s);
            if (ImGui::InvisibleButton("##pad", ImVec2(padW, padH))) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                sequencer_.toggleStep(patIdx, chIdx, s);
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && cell.active) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                cell.cyanAccent = !cell.cyanAccent;
            }
            ImGui::PopID();

            if (cell.active) {
                const ImU32 glow = cell.cyanAccent ? Palette::CyanGlow : Palette::AmberGlow;
                const ImU32 core = cell.cyanAccent ? Palette::CyanBright : Palette::AmberBright;
                const ImU32 base = cell.cyanAccent ? Palette::CyanCore : Palette::AmberCore;
                dl->AddRectFilled(ImVec2(p0.x - 1.0f, p0.y - 1.0f), ImVec2(p1.x + 1.0f, p1.y + 1.0f), glow, 6.0f);
                dl->AddRectFilledMultiColor(p0, p1, core, core, base, base);
                dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 70), 5.0f, 0, 1.0f);
            } else {
                const ImU32 offCol = ((s / 4) % 2 == 0) ? Palette::BgPadOff : IM_COL32(34, 41, 55, 255);
                dl->AddRectFilled(p0, p1, offCol, 5.0f);
                dl->AddRect(p0, p1, Palette::BorderSubtle, 5.0f, 0, 1.0f);
            }
            if (s == playingStep) dl->AddRect(p0, p1, Palette::AmberBright, 5.0f, 0, 2.0f);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void SoundroomApp::renderNoteCanvasTab() {
    auto tr = engine_.getTransportSnapshot();
    auto& state = sequencer_.state();
    if (state.patterns.empty() || state.channels.empty()) return;
    const int patIdx = (std::max)(0, (std::min)(static_cast<int>(state.patterns.size()) - 1, tr.activePatternIndex));
    const int chIdx = (std::max)(0, (std::min)(static_cast<int>(state.channels.size()) - 1, selectedChannel_));

    // Row 1: Channel, Scale Highlighting, Chord Stamp, Ghost Notes, Slide
    const char* keys[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    const char* scales[] = {"Chrom","Major","Minor","HarmMin","Dorian","Phryg","Pent"};
    const char* chords[] = {"Single","Maj","Min","Min7","Maj7"};
    ImGui::SetNextItemWidth(44.0f); ImGui::Combo("##Root", &scaleRootKey_, keys, 12);
    ImGui::SameLine(0, 3);
    ImGui::SetNextItemWidth(72.0f); ImGui::Combo("##Scale", &scaleTypeIdx_, scales, 7);
    ImGui::SameLine(0, 4);
    ImGui::SetNextItemWidth(62.0f); ImGui::Combo("##Chord", &chordStampType_, chords, 5);
    ImGui::SameLine(0, 4); ImGui::Checkbox("Ghost", &showGhostNotes_);
    ImGui::SameLine(0, 4); ImGui::Checkbox("Slide", &slideDrawMode_);

    // Row 2: Power Tools (Arp, Strum, Humanize, Riff Machine, Snap Scale, Quantize, Octave)
    if (ImGui::SmallButton("Arp")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sequencer_.arpeggiateNotes(patIdx, chIdx, static_cast<ArpDirection>(arpDirIdx_), 120.0, 2, 0.85f);
        arpDirIdx_ = (arpDirIdx_ + 1) % 4;
    }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("Strum")) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.strumNotes(patIdx, chIdx, 36.0, -0.05f); }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("Humanize")) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.humanizeNotes(patIdx, chIdx, 18.0, 0.12f); }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("Chords")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sequencer_.generateChordProgression(patIdx, chIdx, scaleRootKey_, static_cast<ScaleType>(scaleTypeIdx_), VoiceLeadingMode::TopDown, chordSeed_++);
    }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("Riff")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sequencer_.generateRiff(patIdx, chIdx, scaleRootKey_, static_cast<ScaleType>(scaleTypeIdx_), riffSeed_++);
    }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("ScaleSnap")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sequencer_.snapNotesToScale(patIdx, chIdx, scaleRootKey_, static_cast<ScaleType>(scaleTypeIdx_));
    }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("Q16")) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.quantizeNotes(patIdx, chIdx, static_cast<double>(kPpq) / 4.0); }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("-12")) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.transposeNotes(patIdx, chIdx, -12); }
    ImGui::SameLine(0, 3);
    if (ImGui::SmallButton("+12")) { std::lock_guard<std::mutex> lock(stateMutex_); sequencer_.transposeNotes(patIdx, chIdx, 12); }

    const float velLaneH = 38.0f;
    const float gridAreaH = (std::max)(100.0f, ImGui::GetContentRegionAvail().y - velLaneH - 4.0f);

    ImGui::BeginChild("##PianoRollGrid", ImVec2(0.0f, gridAreaH), true);
    const int highNote = 84, lowNote = 36;
    const float keyW = 46.0f, rowH = 15.0f, stepW = 28.0f;
    const int totalSteps = state.patterns[patIdx].stepCount;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ScaleType activeScale = static_cast<ScaleType>(scaleTypeIdx_);

    for (int pitch = highNote; pitch >= lowNote; --pitch) {
        const float y0 = origin.y + static_cast<float>(highNote - pitch) * rowH;
        const bool black = isBlackKey(pitch);
        const bool inScale = Sequencer::isPitchInScale(pitch, scaleRootKey_, activeScale);
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + keyW, y0 + rowH - 1.0f),
                          black ? IM_COL32(28, 32, 42, 255) : IM_COL32(215, 222, 232, 255));
        if (pitch % 12 == 0) dl->AddText(ImVec2(origin.x + 4.0f, y0), IM_COL32(20, 24, 32, 255), midiNoteLabel(pitch).c_str());

        for (int s = 0; s < totalSteps; ++s) {
            const float x0 = origin.x + keyW + static_cast<float>(s) * stepW;
            ImU32 cellCol = inScale ? IM_COL32(31, 39, 54, 255) : IM_COL32(18, 22, 30, 255);
            if (pitch % 12 == scaleRootKey_) cellCol = IM_COL32(42, 50, 66, 255);
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + stepW - 1.0f, y0 + rowH - 1.0f), cellCol);
            if (s % 4 == 0) dl->AddLine(ImVec2(x0, y0), ImVec2(x0, y0 + rowH), IM_COL32(55, 65, 84, 200));
        }
    }

    const double stepTicks = static_cast<double>(kPpq) / 4.0;
    // Ghost Notes from other channels
    if (showGhostNotes_) {
        for (size_t other = 0; other < state.patterns[patIdx].pianoRollNotes.size(); ++other) {
            if (static_cast<int>(other) == chIdx) continue;
            for (const auto& n : state.patterns[patIdx].pianoRollNotes[other]) {
                if (n.pitch < lowNote || n.pitch > highNote) continue;
                const float x0 = origin.x + keyW + static_cast<float>(n.startTick / stepTicks) * stepW;
                const float x1 = x0 + (std::max)(10.0f, static_cast<float>(n.durationTicks / stepTicks) * stepW);
                const float y0 = origin.y + static_cast<float>(highNote - n.pitch) * rowH + 2.0f;
                dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + rowH - 4.0f), IM_COL32(160, 175, 200, 48), 2.0f);
            }
        }
    }

    // Active Channel Notes
    auto& notes = state.patterns[patIdx].pianoRollNotes[chIdx];
    for (const auto& n : notes) {
        if (n.pitch < lowNote || n.pitch > highNote) continue;
        const float x0 = origin.x + keyW + static_cast<float>(n.startTick / stepTicks) * stepW;
        const float x1 = x0 + (std::max)(12.0f, static_cast<float>(n.durationTicks / stepTicks) * stepW);
        const float y0 = origin.y + static_cast<float>(highNote - n.pitch) * rowH + 1.0f;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + rowH - 2.0f), n.slide ? Palette::AmberBright : Palette::CyanCore, 3.0f);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y0 + rowH - 2.0f), IM_COL32(255, 255, 255, 110), 3.0f);
        if (!n.label.empty()) dl->AddText(ImVec2(x0 + 3.0f, y0), Palette::BgDeep, n.label.c_str());
    }

    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##NoteCanvasInteract", ImVec2(keyW + static_cast<float>(totalSteps) * stepW,
                                                          static_cast<float>(highNote - lowNote + 1) * rowH));
    if (ImGui::IsItemHovered()) {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        const int pitch = highNote - static_cast<int>((mp.y - origin.y) / rowH);
        const int step = static_cast<int>((mp.x - (origin.x + keyW)) / stepW);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (mp.x < origin.x + keyW && pitch >= lowNote && pitch <= highNote) {
                engine_.pushLiveMidi({MidiType::NoteOn, chIdx, pitch, 0.85f, 0.0f, 0.0f, false, 0});
            } else if (step >= 0 && step < totalSteps && pitch >= lowNote && pitch <= highNote) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                sequencer_.pushUndoState();
                static const std::vector<std::vector<int>> kChords = {{0}, {0,4,7}, {0,3,7}, {0,3,7,10}, {0,4,7,11}};
                for (int iv : kChords[chordStampType_]) {
                    sequencer_.addNote(patIdx, chIdx, static_cast<double>(step) * stepTicks,
                                       stepTicks * 2.0, pitch + iv, 0.85f, slideDrawMode_);
                }
                engine_.pushLiveMidi({MidiType::NoteOn, chIdx, pitch, 0.85f, 0.0f, 0.0f, false, 0});
            }
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && step >= 0) {
            const double clickTick = static_cast<double>(step) * stepTicks;
            std::lock_guard<std::mutex> lock(stateMutex_);
            for (const auto& n : notes) {
                if (n.pitch == pitch && clickTick >= n.startTick && clickTick < n.startTick + n.durationTicks) {
                    sequencer_.removeNote(patIdx, chIdx, n.id);
                    break;
                }
            }
        }
    }
    ImGui::EndChild();

    // Velocity Bar Lane
    ImGui::BeginChild("##NoteVelocityLane", ImVec2(0.0f, velLaneH), true, ImGuiWindowFlags_NoScrollbar);
    const ImVec2 vo = ImGui::GetCursorScreenPos();
    const ImVec2 vs = ImGui::GetContentRegionAvail();
    ImDrawList* vdl = ImGui::GetWindowDrawList();
    vdl->AddText(vo, Palette::TextMuted, "Vel");
    for (auto& n : notes) {
        const float bx = vo.x + keyW + static_cast<float>(n.startTick / stepTicks) * stepW + 4.0f;
        const float bh = clampf(n.velocity, 0.05f, 1.0f) * (vs.y - 4.0f);
        vdl->AddRectFilled(ImVec2(bx, vo.y + vs.y - bh), ImVec2(bx + 6.0f, vo.y + vs.y), Palette::AmberBright, 1.5f);
    }
    ImGui::EndChild();
}

void SoundroomApp::renderMixerInspectorTab() {
    auto& trk = mixer_.track(selectedMixerTrack_);
    ImGui::TextColored(ImVec4(1.0f, 0.69f, 0.18f, 1.0f),
                       "Track %d: %s — 10-Slot FX & Sidechain", selectedMixerTrack_, trk.name.c_str());
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::SetNextItemWidth(72.0f);
    ImGui::SliderFloat("Width", &trk.stereoSeparation, -1.0f, 1.0f, "%.2f");
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::SetNextItemWidth(52.0f);
    if (ImGui::InputInt("SC Trk", &trk.sidechainSourceTrack, 0)) {
        trk.sidechainSourceTrack = (std::max)(0, (std::min)(kMaxMixerTracks - 1, trk.sidechainSourceTrack));
    }
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(72.0f);
    ImGui::SliderFloat("Duck", &trk.sidechainDepth, 0.0f, 0.95f, "%.0f%%");
    ImGui::Separator();

    const float leftW = 195.0f;
    ImGui::BeginChild("##FxSlotList", ImVec2(leftW, 0.0f), true);
    for (int s = 0; s < kMaxFxSlots; ++s) {
        auto* fx = trk.fxSlots[s].get();
        char label[96];
        std::snprintf(label, sizeof(label), "%d: %s", s + 1, fx ? fx->name().c_str() : "(Empty Slot)");
        if (ImGui::Selectable(label, selectedFxSlot_ == s)) selectedFxSlot_ = s;
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##FxParamEditor", ImVec2(0.0f, 0.0f), true);
    const auto fxNames = listBuiltInEffects();
    auto* curFx = trk.fxSlots[selectedFxSlot_].get();
    if (ImGui::BeginCombo("Load PrGt FX (25)", curFx ? curFx->name().c_str() : "(None)")) {
        if (ImGui::Selectable("(Clear Slot)", curFx == nullptr)) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            mixer_.clearEffect(selectedMixerTrack_, selectedFxSlot_);
            curFx = nullptr;
        }
        for (const auto& name : fxNames) {
            if (ImGui::Selectable(name.c_str(), curFx && curFx->name() == name)) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                mixer_.setEffect(selectedMixerTrack_, selectedFxSlot_, name);
                curFx = trk.fxSlots[selectedFxSlot_].get();
            }
        }
        ImGui::EndCombo();
    }

    if (curFx) {
        ImGui::Checkbox("Bypass", &curFx->bypassed);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.0f);
        ImGui::SliderFloat("Mix", &curFx->mix, 0.0f, 1.0f, "%.0f%%");
        if (curFx->hasNativeEditor()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("VST3 GUI")) curFx->openNativeEditor(mainHwnd_);
        }
        ImGui::Separator();
        for (auto& param : curFx->params()) {
            char fmt[32];
            std::snprintf(fmt, sizeof(fmt), "%%.2f %s", param.unit.c_str());
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 62.0f);
            ImGui::SliderFloat(param.name.c_str(), &param.value, param.minValue, param.maxValue, fmt);
            ImGui::SameLine();
            ImGui::PushID(param.id.c_str());
            if (ImGui::SmallButton("Learn")) engine_.midi().armMidiLearn(selectedMixerTrack_, param.name);
            ImGui::PopID();
        }
    } else {
        ImGui::TextDisabled("Load any of the 25 native PrGt FX above or a VST3 from Asset Vault.");
    }
    if (engine_.midi().isLearnArmed()) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.20f, 1.0f), "MIDI Learn Armed: Twist any MIDI CC knob...");
    }
    ImGui::EndChild();
}

void SoundroomApp::renderSignalLoomTab() {
    auto& loom = mixer_.signalLoom();
    const auto fxNames = listBuiltInEffects();

    ImGui::Checkbox("Enable Loom DSP", &loom.enabled);
    ImGui::SameLine(0, 8);
    ImGui::SetNextItemWidth(55.0f);
    if (ImGui::InputInt("Track", &mixer_.signalLoomTrack, 0)) {
        mixer_.signalLoomTrack = (std::max)(1, (std::min)(kMaxMixerTracks - 1, mixer_.signalLoomTrack));
    }
    ImGui::SameLine(0, 8);
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::BeginCombo("##LoomAddFx", fxNames[static_cast<size_t>(loomNewFxIdx_) % fxNames.size()].c_str())) {
        for (int i = 0; i < static_cast<int>(fxNames.size()); ++i) {
            if (ImGui::Selectable(fxNames[i].c_str(), i == loomNewFxIdx_)) loomNewFxIdx_ = i;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("+ Add Node")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        const float ny = 24.0f + static_cast<float>((loom.nodes().size() % 4) * 50);
        const int id = loom.addEffectNode(fxNames[static_cast<size_t>(loomNewFxIdx_) % fxNames.size()], 220.0f, ny);
        loom.connect(1, id, 0.65f);
        loom.connect(id, 2, 0.70f);
        selectedLoomNodeId_ = id;
    }
    ImGui::SameLine(0, 4);
    if (selectedLoomNodeId_ > 2 && ImGui::SmallButton("Delete Node")) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        loom.removeNode(selectedLoomNodeId_);
        selectedLoomNodeId_ = 0;
    }

    ImGui::BeginChild("##SignalLoomCanvas", ImVec2(0.0f, 0.0f), true);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (float x = 0.0f; x < avail.x; x += 24.0f) {
        for (float y = 0.0f; y < avail.y; y += 24.0f) {
            dl->AddCircleFilled(ImVec2(origin.x + x, origin.y + y), 1.0f, IM_COL32(55, 65, 84, 120));
        }
    }

    const ImVec2 nSz(142.0f, 40.0f);

    // Draw live audio cables
    for (const auto& w : loom.wires()) {
        auto* src = loom.findNode(w.fromNodeId);
        auto* dst = loom.findNode(w.toNodeId);
        if (!src || !dst) continue;
        const ImVec2 p0(origin.x + src->posX + nSz.x, origin.y + src->posY + nSz.y * 0.5f);
        const ImVec2 p3(origin.x + dst->posX, origin.y + dst->posY + nSz.y * 0.5f);
        const ImU32 col = (w.fromNodeId == 1 && w.toNodeId == 2) ? Palette::AmberBright : Palette::CyanBright;
        dl->AddBezierCubic(p0, ImVec2(p0.x + 36.0f, p0.y), ImVec2(p3.x - 36.0f, p3.y), p3, col, 1.5f + w.gain);
    }

    // Draw & drag nodes
    for (auto& node : loom.nodes()) {
        const ImVec2 p(origin.x + node.posX, origin.y + node.posY);
        ImU32 accent = Palette::CyanBright;
        if (node.kind == LoomNodeKind::Input) accent = Palette::AmberBright;
        else if (node.kind == LoomNodeKind::Output) accent = Palette::LedGreen;
        else if (node.id == selectedLoomNodeId_) accent = Palette::CoralClip;

        dl->AddRectFilled(p, ImVec2(p.x + nSz.x, p.y + nSz.y), Palette::BgSurface, 6.0f);
        dl->AddRect(p, ImVec2(p.x + nSz.x, p.y + nSz.y), accent, 6.0f, 0, 1.6f);
        dl->AddRectFilled(p, ImVec2(p.x + 5.0f, p.y + nSz.y), accent, 3.0f);
        dl->AddText(ImVec2(p.x + 11.0f, p.y + 5.0f), Palette::TextPrimary, node.label.c_str());
        dl->AddText(ImVec2(p.x + 11.0f, p.y + 21.0f), Palette::TextMuted,
                    node.kind == LoomNodeKind::Effect ? (node.bypassed ? "Bypassed" : "Active DSP") : "Bus");

        ImGui::SetCursorScreenPos(p);
        ImGui::PushID(80000 + node.id);
        ImGui::InvisibleButton("##loomNode", nSz);
        if (ImGui::IsItemActivated()) {
            selectedLoomNodeId_ = node.id;
            draggingLoomNodeId_ = node.id;
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && node.kind == LoomNodeKind::Effect) {
            node.bypassed = !node.bypassed;
        }
        ImGui::PopID();
    }

    if (draggingLoomNodeId_ != 0) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (auto* n = loom.findNode(draggingLoomNodeId_)) {
                n->posX = clampf(n->posX + ImGui::GetIO().MouseDelta.x, 4.0f, (std::max)(20.0f, avail.x - nSz.x - 4.0f));
                n->posY = clampf(n->posY + ImGui::GetIO().MouseDelta.y, 4.0f, (std::max)(20.0f, avail.y - nSz.y - 4.0f));
            }
        } else draggingLoomNodeId_ = 0;
    }

    ImGui::EndChild();
}

void SoundroomApp::renderConsoleDeck(float width, float height) {
    ImGui::BeginChild("##ConsoleDeck", ImVec2(width, height), true, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored(ImVec4(0.92f, 0.94f, 0.98f, 1.0f), "Console Deck");
    ImGui::SameLine(0.0f, 14.0f);
    if (ImGui::SmallButton("< Bank")) mixerScrollOffset_ = (std::max)(0, mixerScrollOffset_ - 8);
    ImGui::SameLine();
    if (ImGui::SmallButton("Bank >")) mixerScrollOffset_ = (std::min)(kMaxMixerTracks - 8, mixerScrollOffset_ + 8);
    ImGui::SameLine();
    ImGui::TextDisabled("Tracks %d..%d / 125", mixerScrollOffset_, mixerScrollOffset_ + 7);
    ImGui::Separator();

    const int visibleStrips = 8;
    const float availW = ImGui::GetContentRegionAvail().x;
    const float availH = ImGui::GetContentRegionAvail().y;
    const float stripGap = 4.0f;
    const float stripW = (std::max)(66.0f, (availW - stripGap * static_cast<float>(visibleStrips - 1)) / static_cast<float>(visibleStrips));

    for (int i = 0; i < visibleStrips; ++i) {
        const int trackIdx = (mixerScrollOffset_ + i) % kMaxMixerTracks;
        auto& trk = mixer_.track(trackIdx);
        if (i > 0) ImGui::SameLine(0.0f, stripGap);

        ImGui::PushID(trackIdx);
        const bool isSel = (trackIdx == selectedMixerTrack_);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, isSel ? ImVec4(0.125f, 0.155f, 0.212f, 1.0f) : ImVec4(0.086f, 0.106f, 0.145f, 1.0f));
        ImGui::BeginChild("##Strip", ImVec2(stripW, availH), true, ImGuiWindowFlags_NoScrollbar);

        const char* hdrLabel = (i % 2 == 0) ? "EQ" : "Pan";
        ImGui::SetCursorPosX((stripW - ImGui::CalcTextSize(hdrLabel).x) * 0.5f);
        if (ImGui::Selectable(hdrLabel, isSel, 0, ImVec2(0, 14))) selectedMixerTrack_ = trackIdx;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Track %d: %s", trackIdx, trk.name.c_str());

        const float knobR = (std::min)(13.0f, stripW * 0.19f);
        const float knobRowW = knobR * 4.0f + 6.0f;
        ImGui::SetCursorPosX((stripW - knobRowW) * 0.5f);
        RotaryArcKnob("##eq", &trk.eqTilt, -1.0f, 1.0f, knobR, Palette::LedGreen, "EQ Tilt");
        ImGui::SameLine(0.0f, 6.0f);
        RotaryArcKnob("##pan", &trk.pan, -1.0f, 1.0f, knobR, Palette::AmberBright, "Pan");

        const float btnW = (stripW - 18.0f) * 0.5f;
        ImGui::SetCursorPosX(6.0f);
        if (trk.muted) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.84f, 0.26f, 0.22f, 1.0f));
        if (ImGui::Button("M", ImVec2(btnW, 20.0f))) trk.muted = !trk.muted;
        if (trk.muted) ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 4.0f);
        if (trk.solo) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.92f, 0.64f, 0.14f, 1.0f));
        if (ImGui::Button("S", ImVec2(btnW, 20.0f))) trk.solo = !trk.solo;
        if (trk.solo) ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(0.0f, 2.0f));

        const float faderH = (std::max)(80.0f, availH - 122.0f);
        ImGui::SetCursorPosX(8.0f);
        ImGui::VSliderFloat("##fader", ImVec2(18.0f, faderH), &trk.volume, 0.0f, 1.25f, "");
        if (ImGui::IsItemActive()) selectedMixerTrack_ = trackIdx;

        ImGui::SameLine(0.0f, 8.0f);
        const ImVec2 mOrigin = ImGui::GetCursorScreenPos();
        DrawVerticalDualLedMeter(ImGui::GetWindowDrawList(), mOrigin, ImVec2(14.0f, faderH), trk.peakL, trk.peakR, 18);
        ImGui::Dummy(ImVec2(14.0f, faderH));

        ImGui::SetCursorPosX((stripW - ImGui::CalcTextSize("dB").x) * 0.5f);
        ImGui::TextColored(ImVec4(0.62f, 0.68f, 0.78f, 1.0f), "dB");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s (%.1f dB)", trk.name.c_str(), gainToDb(trk.volume));

        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    ImGui::EndChild();
}

void SoundroomApp::renderEdisonWindow() {
    ImGui::SetNextWindowSize(ImVec2(660.0f, 350.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("PrGt Edison — Audio Recorder & Waveform Editor", &showEdisonWindow_)) {
        ImGui::End(); return;
    }

    auto& ed = engine_.edison();
    const bool rec = ed.isRecording();
    if (rec) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.96f, 0.22f, 0.20f, 1.0f));
    if (ImGui::Button(rec ? "[] Stop Rec" : "o Record", ImVec2(92.0f, 26.0f))) engine_.setRecording(!rec);
    if (rec) ImGui::PopStyleColor();

    ImGui::SameLine();
    ImGui::Checkbox("Master Loopback (uncheck = Live Mic)", &ed.recordInternalMaster);
    ImGui::SameLine();
    ImGui::TextDisabled("| %.2fs (%zu slices)", ed.durationSeconds(), ed.sliceMarkers().size());

    if (ImGui::SmallButton("Normalize")) ed.normalize();
    ImGui::SameLine(); if (ImGui::SmallButton("Trim Silence")) ed.trimSilence();
    ImGui::SameLine(); if (ImGui::SmallButton("Reverse")) ed.reverse();
    ImGui::SameLine(); if (ImGui::SmallButton("Fade In")) ed.applyFadeIn();
    ImGui::SameLine(); if (ImGui::SmallButton("Fade Out")) ed.applyFadeOut();
    ImGui::SameLine(); if (ImGui::SmallButton("Detect Slices")) ed.detectTransients(0.58f);
    ImGui::SameLine(); if (ImGui::SmallButton("Clear")) ed.clear();

    const ImVec2 wAvail = ImGui::GetContentRegionAvail();
    const float waveH = (std::max)(115.0f, wAvail.y - 44.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + wAvail.x, p0.y + waveH);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, Palette::BgDeep, 5.0f);
    dl->AddRect(p0, p1, Palette::BorderSubtle, 5.0f);
    dl->AddLine(ImVec2(p0.x, p0.y + waveH * 0.5f), ImVec2(p1.x, p0.y + waveH * 0.5f), IM_COL32(60, 72, 92, 160));

    const auto bins = ed.buildWaveformPreview(180);
    const float midY = p0.y + waveH * 0.5f;
    const float stepX = (wAvail.x - 8.0f) / static_cast<float>(bins.size());
    for (size_t i = 0; i < bins.size(); ++i) {
        const float x = p0.x + 4.0f + static_cast<float>(i) * stepX;
        const float h = bins[i] * (waveH * 0.45f);
        dl->AddLine(ImVec2(x, midY - h), ImVec2(x, midY + h), Palette::CyanBright, 1.6f);
    }
    const size_t totalF = ed.recordedFrames();
    if (totalF > 0) {
        for (size_t m : ed.sliceMarkers()) {
            const float mx = p0.x + 4.0f + (static_cast<float>(m) / static_cast<float>(totalF)) * (wAvail.x - 8.0f);
            dl->AddLine(ImVec2(mx, p0.y + 2.0f), ImVec2(mx, p1.y - 2.0f), Palette::AmberBright, 1.2f);
        }
    }
    ImGui::Dummy(ImVec2(wAvail.x, waveH));

    if (ImGui::Button("-> Stage Timeline", ImVec2(130.0f, 26.0f)) && ed.recordedFrames() > 0) {
        std::vector<float> l, r; ed.copyStereoAudio(l, r);
        std::lock_guard<std::mutex> lock(stateMutex_);
        auto tr = engine_.getTransportSnapshot();
        sequencer_.addRecordedAudioClip(1, tr.currentTick, l, r, ed.sampleRate(), "Edison Audio", selectedMixerTrack_);
    }
    ImGui::SameLine();
    if (ImGui::Button("-> PrGt SliceX", ImVec2(115.0f, 26.0f)) && ed.recordedFrames() > 0) {
        std::vector<float> l, r; ed.copyStereoAudio(l, r);
        std::lock_guard<std::mutex> lock(stateMutex_);
        int trk = static_cast<int>(sequencer_.state().channels.size()) + 1;
        int ch = sequencer_.addChannel("SliceX Capture", "PrGt SliceX", "Edison Chop", trk, true, 0xFF00D4E8);
        host_.setChannelInstrument(static_cast<size_t>(ch), "PrGt SliceX", "Breakbeat Chop");
        if (auto* inst = host_.getChannelInstrument(static_cast<size_t>(ch))) inst->loadCustomAudio(l, r, ed.sampleRate(), "Edison Chop");
        selectedChannel_ = ch;
    }
    ImGui::SameLine();
    if (ImGui::Button("-> Granulizer", ImVec2(105.0f, 26.0f)) && ed.recordedFrames() > 0) {
        std::vector<float> l, r; ed.copyStereoAudio(l, r);
        std::lock_guard<std::mutex> lock(stateMutex_);
        int trk = static_cast<int>(sequencer_.state().channels.size()) + 1;
        int ch = sequencer_.addChannel("Granular Cloud", "PrGt Granulizer", "Edison Cloud", trk, true, 0xFF00D4E8);
        host_.setChannelInstrument(static_cast<size_t>(ch), "PrGt Granulizer", "Obsidian Cloud");
        if (auto* inst = host_.getChannelInstrument(static_cast<size_t>(ch))) inst->loadCustomAudio(l, r, ed.sampleRate(), "Edison Cloud");
        selectedChannel_ = ch;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(145.0f); ImGui::InputText("##EdWav", edisonExportBuf_, sizeof(edisonExportBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Save WAV") && ed.recordedFrames() > 0) ed.saveWav(edisonExportBuf_);

    ImGui::End();
}

void SoundroomApp::renderAnalyzerWindow() {
    ImGui::SetNextWindowSize(ImVec2(620.0f, 320.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("PrGt Wave Candy — FFT Spectrum, LUFS & Stereo Vectorscope", &showAnalyzerWindow_)) {
        ImGui::End(); return;
    }

    const auto snap = mixer_.analyzer().getSnapshot();
    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.22f, 1.0f),
                       "Momentary: %.1f LUFS  |  Short-Term: %.1f LUFS  |  True Peak: %.1f dBFS  |  Phase: %+.2f",
                       snap.momentaryLufs, snap.shortTermLufs, snap.truePeakDb, snap.phaseCorrelation);
    ImGui::Separator();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float scopeSize = (std::min)(180.0f, avail.y - 8.0f);
    const float specW = (std::max)(200.0f, avail.x - scopeSize - 12.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // 64-Band Log FFT Spectrum Bars
    dl->AddRectFilled(p0, ImVec2(p0.x + specW, p0.y + scopeSize), Palette::BgDeep, 5.0f);
    dl->AddRect(p0, ImVec2(p0.x + specW, p0.y + scopeSize), Palette::BorderSubtle, 5.0f);
    const float barW = (specW - 8.0f) / 64.0f;
    for (int b = 0; b < 64; ++b) {
        const float norm = clampf((snap.spectrumDb[b] + 85.0f) / 85.0f, 0.0f, 1.0f);
        const float bh = norm * (scopeSize - 10.0f);
        const float x0 = p0.x + 4.0f + static_cast<float>(b) * barW;
        const ImU32 col = (b < 20) ? Palette::AmberBright : ((b < 46) ? Palette::CyanBright : Palette::TealClip);
        dl->AddRectFilled(ImVec2(x0, p0.y + scopeSize - 4.0f - bh), ImVec2(x0 + barW - 1.5f, p0.y + scopeSize - 4.0f), col, 1.0f);
    }

    // Stereo Lissajous Vectorscope
    const ImVec2 sp0(p0.x + specW + 10.0f, p0.y);
    const ImVec2 scCenter(sp0.x + scopeSize * 0.5f, sp0.y + scopeSize * 0.5f);
    dl->AddRectFilled(sp0, ImVec2(sp0.x + scopeSize, sp0.y + scopeSize), Palette::BgDeep, 5.0f);
    dl->AddRect(sp0, ImVec2(sp0.x + scopeSize, sp0.y + scopeSize), Palette::BorderSubtle, 5.0f);
    dl->AddCircle(scCenter, scopeSize * 0.44f, IM_COL32(48, 58, 76, 180), 32);
    dl->AddLine(ImVec2(sp0.x, scCenter.y), ImVec2(sp0.x + scopeSize, scCenter.y), IM_COL32(48, 58, 76, 140));
    dl->AddLine(ImVec2(scCenter.x, sp0.y), ImVec2(scCenter.x, sp0.y + scopeSize), IM_COL32(48, 58, 76, 140));
    for (size_t k = 0; k < snap.vectorX.size(); ++k) {
        const float vx = scCenter.x + snap.vectorX[k] * (scopeSize * 0.44f);
        const float vy = scCenter.y - snap.vectorY[k] * (scopeSize * 0.44f);
        dl->AddCircleFilled(ImVec2(vx, vy), 1.6f, Palette::CyanBright);
    }
    ImGui::Dummy(ImVec2(avail.x, scopeSize));
    ImGui::End();
}

void SoundroomApp::renderInstrumentInspectorPopup() {
    auto& channels = sequencer_.state().channels;
    if (channels.empty()) return;
    const int chIdx = (std::max)(0, (std::min)(static_cast<int>(channels.size()) - 1, selectedChannel_));
    auto* inst = host_.getChannelInstrument(static_cast<size_t>(chIdx));
    if (!inst) return;

    ImGui::SetNextWindowSize(ImVec2(400.0f, 340.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("PrGt Channel Instrument Inspector", &showInstrumentEditor_)) {
        ImGui::End(); return;
    }

    ImGui::TextColored(ImVec4(1.0f, 0.69f, 0.18f, 1.0f), "%s (%s)", channels[chIdx].name.c_str(), inst->name().c_str());
    if (inst->hasNativeEditor()) {
        if (ImGui::Button("Open Native VST3 Plugin Window")) inst->openNativeEditor(mainHwnd_);
        ImGui::SetNextItemWidth(175.0f); ImGui::InputText("##VstPre", vstPresetPathBuf_, sizeof(vstPresetPathBuf_));
    }

    const auto presets = listPresetsForInstrument(inst->typeName());
    if (!presets.empty() && ImGui::BeginCombo("Preset", inst->activePreset().c_str())) {
        for (const auto& pr : presets) {
            if (ImGui::Selectable(pr.c_str(), pr == inst->activePreset())) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                inst->loadPreset(pr);
                channels[chIdx].presetOrSample = pr;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::Separator();
    for (auto& p : inst->params()) {
        char fmt[32]; std::snprintf(fmt, sizeof(fmt), "%%.2f %s", p.unit.c_str());
        ImGui::SliderFloat(p.name.c_str(), &p.value, p.minValue, p.maxValue, fmt);
    }
    ImGui::Separator();
    if (ImGui::Button("Audition C4", ImVec2(120.0f, 26.0f))) {
        engine_.pushLiveMidi({MidiType::NoteOn, chIdx, 60, 0.88f, 0.0f, 0.0f, false, 0});
    }
    ImGui::End();
}


void SoundroomApp::renderCopilotWindow() {
    ImGui::SetNextWindowSize(ImVec2(520.0f, 320.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("PrGt Copilot — Offline Studio Command Assistant", &showCopilotWindow_)) {
        ImGui::End();
        return;
    }

    ImGui::TextDisabled("Examples: 'set bpm 140' | 'add luxeverb to track 2' | 'lower bass by 6 db' | 'generate drill loop' | 'generate chords'");
    ImGui::Separator();

    ImGui::BeginChild("##CopilotLog", ImVec2(0.0f, -34.0f), true);
    if (copilotLog_.empty()) {
        ImGui::TextColored(ImVec4(0.18f, 0.90f, 0.96f, 1.0f), "PrGt Copilot Ready. Type a studio command below or click a quick macro.");
    }
    for (const auto& line : copilotLog_) {
        ImGui::TextWrapped("%s", line.c_str());
    }
    ImGui::EndChild();

    bool submit = ImGui::InputTextWithHint("##CopilotIn", "Ask PrGt Copilot to mix, route, or generate...",
                                           copilotInputBuf_, sizeof(copilotInputBuf_),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Run", ImVec2(64.0f, 0.0f))) submit = true;

    if (submit && copilotInputBuf_[0] != '\0') {
        const std::string cmd(copilotInputBuf_);
        copilotLog_.push_back("> " + cmd);
        AssistantResult res;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            res = StudioAssistant::executeCommand(cmd, engine_, sequencer_, mixer_, host_,
                                                  selectedChannel_, selectedMixerTrack_);
        }
        if (res.requestDumpLogger) {
            std::vector<float> l, r;
            if (engine_.audioLogger().extractLastSeconds(30.0, l, r) > 0) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                sequencer_.addRecordedAudioClip(1, engine_.getTransportSnapshot().currentTick, l, r,
                                                engine_.audioLogger().sampleRate(), "Audio Logger 30s", selectedMixerTrack_);
            }
        }
        if (res.requestSplitStems && engine_.edison().recordedFrames() > 0) {
            std::vector<float> l, r; engine_.edison().copyStereoAudio(l, r);
            auto st = StemSplitter::separate4Stems(l, r, engine_.edison().sampleRate());
            std::lock_guard<std::mutex> lock(stateMutex_);
            const double t0 = engine_.getTransportSnapshot().currentTick;
            sequencer_.addRecordedAudioClip(0, t0, st.drumsL,  st.drumsR,  st.sampleRate, "Stem: Drums",  1);
            sequencer_.addRecordedAudioClip(1, t0, st.bassL,   st.bassR,   st.sampleRate, "Stem: Bass",   5);
            sequencer_.addRecordedAudioClip(2, t0, st.vocalsL, st.vocalsR, st.sampleRate, "Stem: Vocals", 6);
            sequencer_.addRecordedAudioClip(3, t0, st.otherL,  st.otherR,  st.sampleRate, "Stem: Other",  7);
        }
        copilotLog_.push_back("Copilot: " + res.reply);
        copilotInputBuf_[0] = '\0';
    }
    ImGui::End();
}

void SoundroomApp::renderModalsAndPopups() {
    if (showExportPopup_) { ImGui::OpenPopup("Export Mixdown WAV & Stems"); showExportPopup_ = false; }
    if (ImGui::BeginPopupModal("Export Mixdown WAV & Stems", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const char* depths[] = {"16-bit PCM", "24-bit Studio PCM"};
        ImGui::InputText("Master WAV File", exportPathBuf_, sizeof(exportPathBuf_));
        ImGui::InputText("Stems Folder", stemsDirBuf_, sizeof(stemsDirBuf_));
        ImGui::Combo("Bit Depth", &exportBitDepthIdx_, depths, 2);
        ImGui::SliderFloat("Duration (sec)", &exportSeconds_, 2.0f, 180.0f, "%.1f s");
        const uint16_t bits = (exportBitDepthIdx_ == 0) ? 16 : 24;
        if (ImGui::Button("Render Master WAV", ImVec2(150.0f, 0.0f))) {
            const bool ok = exportMixdownWav(exportPathBuf_, exportSeconds_, bits);
            statusBanner_ = ok ? ("Exported " + std::string(exportPathBuf_)) : "Export failed";
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Batch Export All Stems", ImVec2(170.0f, 0.0f))) {
            const int cnt = exportAllStems(stemsDirBuf_, exportSeconds_, bits);
            statusBanner_ = "Exported " + std::to_string(cnt) + " stems to " + std::string(stemsDirBuf_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (showAddInstrumentPopup_) { ImGui::OpenPopup("Add PrGt Instrument"); showAddInstrumentPopup_ = false; }
    if (ImGui::BeginPopupModal("Add PrGt Instrument", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Choose a native PrGt generator (15 built-in):");
        ImGui::Separator();
        int col = 0;
        for (const auto& inst : listBuiltInInstruments()) {
            if (col % 2 == 1) ImGui::SameLine();
            if (ImGui::Button(inst.c_str(), ImVec2(175.0f, 26.0f))) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                auto presets = listPresetsForInstrument(inst);
                const std::string pr = presets.empty() ? "Default" : presets.front();
                int trk = static_cast<int>(sequencer_.state().channels.size()) + 1;
                int ch = sequencer_.addChannel(inst, inst, pr, trk, true, 0xFF00D4E8);
                host_.setChannelInstrument(static_cast<size_t>(ch), inst, pr);
                selectedChannel_ = ch;
                showInstrumentEditor_ = true;
                ImGui::CloseCurrentPopup();
            }
            col++;
        }
        ImGui::Separator();
        if (ImGui::Button("Close", ImVec2(358.0f, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

} // namespace prgt::ui
