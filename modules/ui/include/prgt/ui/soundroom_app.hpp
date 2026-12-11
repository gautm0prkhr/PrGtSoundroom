#pragma once

#include "prgt/engine/audio_engine.hpp"
#include "prgt/host/instrument.hpp"
#include "prgt/mixer/mixer.hpp"
#include "prgt/sequencer/sequencer.hpp"
#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace prgt::ui {

class SoundroomApp {
public:
    SoundroomApp();
    ~SoundroomApp();

    void initialize(void* mainWindowHwnd = nullptr);
    void shutdown();
    void renderFrame();

    bool exportMixdownWav(const std::string& filePath, double durationSeconds, uint16_t bitsPerSample = 24);
    int exportAllStems(const std::string& outputFolder, double durationSeconds, uint16_t bitsPerSample = 24);

private:
    void audioCallback(AudioBuffer& output,
                       const TransportState& transport,
                       double startTick,
                       double endTick,
                       std::vector<MidiEvent>& liveEvents);

    void handleTypingPianoInput();
    void syncHostWithSequencer();
    void renderTopBar();
    void renderAssetVault(float width, float height);
    void renderStageTimeline(float width, float height);
    void renderBottomLeftTabs(float width, float height);
    void renderPulseGridTab();
    void renderNoteCanvasTab();
    void renderMixerInspectorTab();
    void renderSignalLoomTab();
    void renderConsoleDeck(float width, float height);
    void renderEdisonWindow();
    void renderAnalyzerWindow();
    void renderCopilotWindow();
    void renderInstrumentInspectorPopup();
    void renderModalsAndPopups();

    AudioEngine engine_;
    Sequencer sequencer_;
    Mixer mixer_;
    PluginHost host_;
    mutable std::mutex stateMutex_;
    void* mainHwnd_ = nullptr;

    // UI State
    char searchBuf_[128] = "";
    int selectedChannel_ = 0;
    int selectedMixerTrack_ = 1;
    int selectedFxSlot_ = 0;
    int mixerScrollOffset_ = 1;
    int activeBottomTab_ = 0;
    float timelineZoom_ = 0.022f;
    bool razorToolActive_ = false;
    bool snapToBeat_ = true;

    // Interactive Timeline Drag State
    uint64_t draggingClipId_ = 0;
    bool resizingClip_ = false;
    double dragStartOffsetTicks_ = 0.0;
    uint64_t draggingAutoClipId_ = 0;
    int draggingAutoPointIdx_ = -1;

    // Interactive Signal Loom Drag State
    int draggingLoomNodeId_ = 0;
    int selectedLoomNodeId_ = 0;
    int loomNewFxIdx_ = 2;

    // Note Canvas (Piano Roll) Power Tools
    int chordStampType_ = 0;
    int scaleRootKey_ = 2;       // D
    int scaleTypeIdx_ = 2;       // Natural Minor
    int arpDirIdx_ = 0;
    bool showGhostNotes_ = true;
    bool slideDrawMode_ = false;
    uint32_t riffSeed_ = 1;

    // Typing-to-Piano
    bool typingPianoEnabled_ = true;
    int typingOctave_ = 4; // C4 base
    std::array<bool, 16> typingKeyHeld_{};

    // Popups & Floating Studio Windows
    bool showExportPopup_ = false;
    bool showAddInstrumentPopup_ = false;
    bool showEdisonWindow_ = false;
    bool showAnalyzerWindow_ = false;
    bool showInstrumentEditor_ = false;
    bool showCopilotWindow_ = false;
    int selectedGenreIdx_ = 0;
    uint32_t chordSeed_ = 1;
    char copilotInputBuf_[256] = "";
    std::vector<std::string> copilotLog_;

    std::vector<AsioDriverInfo> asioDrivers_;
    std::vector<MidiDeviceInfo> midiDevices_;
    char projectPathBuf_[260] = "session.prgt";
    char midiFilePathBuf_[260] = "pattern.mid";
    char exportPathBuf_[260] = "PrGt_Soundroom_Mixdown.wav";
    char stemsDirBuf_[260] = "PrGt_Stems";
    char edisonExportBuf_[260] = "PrGt_Edison_Capture.wav";
    char vstPresetPathBuf_[260] = "plugin.vstpreset";
    float exportSeconds_ = 8.0f;
    int exportBitDepthIdx_ = 1; // 0=16-bit, 1=24-bit
    std::string statusBanner_ = "Ready";
};

} // namespace prgt::ui
