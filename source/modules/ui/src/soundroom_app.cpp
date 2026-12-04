// File: modules/ui/src/soundroom_app.cpp
// Purpose: Complete Dear ImGui workspace for PrGt Soundroom v0.5 (all v0.1-v0.5 features wired)
#include "prgt/ui/soundroom_app.hpp"
#include "prgt/host/sampler_plugin.hpp"
#include "prgt/mixer/signal_loom.hpp"
#include "prgt/sequencer/offline_exporter.hpp"
#include "prgt/sequencer/project_serializer.hpp"
#include "prgt/ui/theme.hpp"

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace prgt::ui {

namespace {

std::string midiNoteName(uint8_t note) {
    static constexpr const char* kPitchNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int octave = static_cast<int>(note / 12) - 1;
    return std::string(kPitchNames[note % 12]) + std::to_string(octave);
}

bool isBlackKey(uint8_t note) noexcept {
    const int n = note % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}

void drawVerticalMeter(ImDrawList* dl, ImVec2 pos, ImVec2 size, float peakLinear) {
    const float db = (peakLinear > 1e-5f) ? (20.0f * std::log10(peakLinear)) : -60.0f;
    const float norm = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);

    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(15, 17, 21, 255), 2.0f);
    if (norm > 0.005f) {
        const float fillH = size.y * norm;
        const ImU32 col = (peakLinear >= 0.98f) ? ThemePalette::kCrimsonClip
                        : (peakLinear >= 0.70f) ? ThemePalette::kAmberActive
                                                : ThemePalette::kEmeraldOk;
        dl->AddRectFilled(ImVec2(pos.x + 1.0f, pos.y + size.y - fillH),
                          ImVec2(pos.x + size.x - 1.0f, pos.y + size.y), col, 2.0f);
    }
    dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), ThemePalette::kBorderSubtle, 2.0f);
}

} // namespace

SoundroomApp::SoundroomApp() {
    midiDevices_ = engine::WinMmMidiInput::enumerateDevices();
    asioDrivers_ = engine::AsioBackend::enumerateDrivers();
    rescanVst3Plugins();
}

SoundroomApp::~SoundroomApp() {
    shutdownAudio();
}

void SoundroomApp::renderDeviceBlock(engine::StereoBuffer& out, uint32_t frames, double sampleRate) {
    std::unique_lock guard(renderGate_, std::try_to_lock);
    if (guard.owns_lock()) project_.renderAudioBlock(out, frames, sampleRate);
    else out.clear(frames);
}

bool SoundroomApp::initializeAudio(engine::WasapiMode mode) {
    shutdownAudio();

    std::string err;
    const bool ok = wasapiBackend_.start(
        [this](engine::StereoBuffer& out, uint32_t frames, double sr) {
            renderDeviceBlock(out, frames, sr);
        },
        err,
        mode);

    if (ok) {
        activeDriver_ = (mode == engine::WasapiMode::Exclusive)
                      ? ActiveDriverKind::WasapiExclusive
                      : ActiveDriverKind::WasapiShared;
        selectedAsioIndex_ = -1;
        project_.prepareAudio(wasapiBackend_.sampleRate());
        statusBanner_ = std::string(mode == engine::WasapiMode::Exclusive ? "WASAPI Exclusive" : "WASAPI Shared") +
                        " online (" + std::to_string(static_cast<int>(wasapiBackend_.sampleRate())) + " Hz)";
    } else {
        statusBanner_ = "Audio Engine error: " + err;
    }
    return ok;
}

bool SoundroomApp::switchToAsioDriver(std::size_t driverIndex) {
    if (driverIndex >= asioDrivers_.size()) return false;
    shutdownAudio();

    std::string err;
    const bool ok = asioBackend_.start(
        asioDrivers_[driverIndex],
        mainHwnd_,
        [this](engine::StereoBuffer& out, uint32_t frames, double sr) {
            renderDeviceBlock(out, frames, sr);
        },
        err);

    if (ok) {
        activeDriver_ = ActiveDriverKind::Asio;
        selectedAsioIndex_ = static_cast<int>(driverIndex);
        project_.prepareAudio(asioBackend_.sampleRate());
        statusBanner_ = "ASIO Active: " + asioDrivers_[driverIndex].name +
                        " (" + std::to_string(asioBackend_.bufferFrames()) + " frames)";
        return true;
    }

    statusBanner_ = "ASIO failed (" + err + ") — reverting to WASAPI Shared.";
    initializeAudio(engine::WasapiMode::Shared);
    return false;
}

void SoundroomApp::shutdownAudio() {
    if (recordingActive_) {
        wasapiBackend_.stopCapture();
        recordingActive_ = false;
    }
    asioBackend_.stop();
    wasapiBackend_.stop();
    project_.midiInput().close();
}

void SoundroomApp::toggleRecording() {
    if (!recordingActive_) {
        recLeft_.clear();
        recRight_.clear();
        recordStartTick_ = project_.transport().currentTick();
        std::string err;
        if (wasapiBackend_.startCapture(err)) {
            recordingActive_ = true;
            project_.setPlaybackMode(sequencer::PlaybackMode::Stage);
            project_.transport().setPlaying(true);
            statusBanner_ = "Recording live WASAPI audio input to Stage Timeline...";
        } else {
            statusBanner_ = "Audio capture failed: " + err;
        }
    } else {
        wasapiBackend_.drainCapturedAudio(recLeft_, recRight_);
        wasapiBackend_.stopCapture();
        recordingActive_ = false;

        if (!recLeft_.empty()) {
            auto wav = std::make_shared<engine::WavAudioData>();
            wav->sampleRate = wasapiBackend_.captureSampleRate();
            wav->left       = std::move(recLeft_);
            wav->right      = std::move(recRight_);
            const std::string takeName = "Rec Take " + std::to_string(++recordingTakeCounter_);
            project_.addAudioClipAsset(takeName, "", wav, true, 2, recordStartTick_);
            statusBanner_ = "Committed '" + takeName + "' to Stage Timeline Lane 3.";
        } else {
            statusBanner_ = "Recording stopped (no audio frames captured).";
        }
    }
}

void SoundroomApp::pollLiveAudioRecording() {
    if (recordingActive_) {
        wasapiBackend_.drainCapturedAudio(recLeft_, recRight_);
    }
}

std::filesystem::path SoundroomApp::openFileDialog(const wchar_t* filter, const wchar_t* title) const {
    wchar_t fileBuf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = static_cast<HWND>(mainHwnd_);
    ofn.lpstrFilter = filter;
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = title;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return std::filesystem::path(fileBuf);
    }
    return {};
}

std::filesystem::path SoundroomApp::saveFileDialog(const wchar_t* filter, const wchar_t* defaultExt, const wchar_t* title) const {
    wchar_t fileBuf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = static_cast<HWND>(mainHwnd_);
    ofn.lpstrFilter = filter;
    ofn.lpstrDefExt = defaultExt;
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = title;
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        return std::filesystem::path(fileBuf);
    }
    return {};
}

void SoundroomApp::rescanVst3Plugins() {
    auto roots = host::Vst3Scanner::defaultSearchPaths();
    if (!customVst3Dir_.empty()) {
        std::filesystem::path customPath(customVst3Dir_);
        if (std::find(roots.begin(), roots.end(), customPath) == roots.end()) {
            roots.push_back(customPath);
        }
    }
    discoveredVst3s_ = host::Vst3Scanner::scanDirectories(roots);
}

void SoundroomApp::addVst3InstrumentFromPath(const std::filesystem::path& path) {
    auto instance = std::make_shared<host::Vst3PluginInstance>();
    std::string err;
    if (!instance->load(path, err)) {
        statusBanner_ = "VST3 Load Failed: " + err;
        return;
    }

    uint32_t newId = 0;
    {
        std::lock_guard<std::mutex> lock(project_.mutex());
        instance->prepare(project_.transport().sampleRate(), engine::kMaxBlockSize);

        sequencer::InstrumentSlot slot{};
        newId             = static_cast<uint32_t>(project_.instruments().size());
        slot.id           = newId;
        slot.name         = instance->displayName();
        slot.sourcePath   = path.string();
        slot.stripIndex   = std::min<uint32_t>(newId + 1, mixer::ConsoleDeck::kNumStrips - 1);
        slot.defaultPitch = 60;
        slot.plugin       = instance;
        project_.instruments().push_back(std::move(slot));

        for (auto& m : project_.motifs()) {
            m.ensurePulseRow(newId, 60);
        }
    }
    project_.setSelectedInstrumentIndex(newId);
    statusBanner_ = "Loaded VST3 instrument: " + instance->displayName();
}

void SoundroomApp::addSamplerFromWavPath(const std::filesystem::path& wavPath) {
    auto sampler = std::make_shared<host::PrGtSamplerPlugin>();
    std::string err;
    if (!sampler->loadSampleFromFile(wavPath, err)) {
        statusBanner_ = "WAV load failed: " + err;
        return;
    }

    uint32_t newId = 0;
    {
        std::lock_guard<std::mutex> lock(project_.mutex());
        sampler->prepare(project_.transport().sampleRate(), engine::kMaxBlockSize);

        sequencer::InstrumentSlot slot{};
        newId             = static_cast<uint32_t>(project_.instruments().size());
        slot.id           = newId;
        slot.name         = wavPath.stem().string();
        slot.sourcePath   = wavPath.string();
        slot.stripIndex   = std::min<uint32_t>(newId + 1, mixer::ConsoleDeck::kNumStrips - 1);
        slot.defaultPitch = 60;
        slot.plugin       = sampler;
        project_.instruments().push_back(std::move(slot));

        for (auto& m : project_.motifs()) {
            m.ensurePulseRow(newId, 60);
        }
    }
    project_.setSelectedInstrumentIndex(newId);
    statusBanner_ = "Loaded WAV into PrGt Sampler: " + wavPath.filename().string();
}

void SoundroomApp::importAudioClipFromWavPath(const std::filesystem::path& wavPath) {
    auto data = std::make_shared<engine::WavAudioData>();
    std::string err;
    if (!engine::loadWavFile(wavPath, *data, err)) {
        statusBanner_ = "Audio Clip load failed: " + err;
        return;
    }
    project_.addAudioClipAsset(wavPath.stem().string(), wavPath.string(), data, true, 2, 0.0);
    project_.setPlaybackMode(sequencer::PlaybackMode::Stage);
    statusBanner_ = "Placed WAV Audio Clip onto Stage Timeline: " + wavPath.filename().string();
}

void SoundroomApp::openExternalUrl(const char* url) {
    if (!url) return;
    int wideLen = MultiByteToWideChar(CP_UTF8, 0, url, -1, nullptr, 0);
    if (wideLen <= 0) return;
    std::wstring wideUrl(static_cast<std::size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wideUrl.data(), wideLen);
    ShellExecuteW(nullptr, L"open", wideUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void SoundroomApp::handleGlobalShortcuts() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;

    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        project_.transport().setPlaying(!project_.transport().isPlaying());
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        if (io.KeyShift) {
            if (project_.history().redo()) statusBanner_ = "Redo applied.";
        } else {
            if (project_.history().undo()) statusBanner_ = "Undo applied.";
        }
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        if (project_.history().redo()) statusBanner_ = "Redo applied.";
    }
}

void SoundroomApp::renderFrame() {
    handleGlobalShortcuts();
    pollLiveAudioRecording();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::SetNextWindowViewport(vp->ID);

    const ImGuiWindowFlags hostFlags =
        ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("PrGtSoundroomDockHost", nullptr, hostFlags);
    ImGui::PopStyleVar(3);

    renderTopBar();

    const ImGuiID dockId = ImGui::GetID("PrGtMainDockSpace");
    ImGui::DockSpace(dockId, ImVec2(0.0f, -26.0f), ImGuiDockNodeFlags_None);

    ImGui::Separator();
    ImGui::SetCursorPosX(10.0f);
    ImGui::TextColored(ImColor(ThemePalette::kTextMuted).Value,
                       "PrGt Soundroom v0.5.0 (Lock-Free Snap #%llu)  |  %s",
                       static_cast<unsigned long long>(project_.snapshotStore().currentVersion()),
                       statusBanner_.c_str());

    ImGui::End();

    renderAssetVault();
    renderInstrumentBay();
    renderNoteCanvas();
    renderStageTimeline();
    renderConsoleDeck();
    renderSignalLoomWindow();
}

void SoundroomApp::renderTopBar() {
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Save Project (.prgt)...")) {
                auto p = saveFileDialog(L"PrGt Project (*.prgt)\0*.prgt\0All Files\0*.*\0", L"prgt", L"Save PrGt Project");
                if (!p.empty()) {
                    std::string err;
                    if (sequencer::PrgtProjectSerializer::saveToFile(project_, p, err)) {
                        statusBanner_ = "Saved project: " + p.filename().string();
                    } else {
                        statusBanner_ = "Save failed: " + err;
                    }
                }
            }
            if (ImGui::MenuItem("Open Project (.prgt)...")) {
                auto p = openFileDialog(L"PrGt Project (*.prgt)\0*.prgt\0All Files\0*.*\0", L"Open PrGt Project");
                if (!p.empty()) {
                    std::string err;
                    if (sequencer::PrgtProjectSerializer::loadFromFile(project_, p, err)) {
                        statusBanner_ = "Loaded project: " + p.filename().string();
                    } else {
                        statusBanner_ = "Load failed: " + err;
                    }
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Import WAV -> PrGt Sampler...")) {
                auto p = openFileDialog(L"WAV Audio (*.wav)\0*.wav\0All Files\0*.*\0", L"Load WAV Sample");
                if (!p.empty()) addSamplerFromWavPath(p);
            }
            if (ImGui::MenuItem("Import WAV -> Stage Audio Clip...")) {
                auto p = openFileDialog(L"WAV Audio (*.wav)\0*.wav\0All Files\0*.*\0", L"Import WAV Audio Clip");
                if (!p.empty()) importAudioClipFromWavPath(p);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Export Master WAV (4 Bars, 16-bit)...")) {
                auto p = saveFileDialog(L"WAV Audio (*.wav)\0*.wav\0", L"wav", L"Export Master WAV");
                if (!p.empty()) {
                    std::string err;
                    std::lock_guard guard(renderGate_);
                    if (sequencer::OfflineWavExporter::exportMasterWav(project_, p, 4.0, 48000.0, false, err)) {
                        statusBanner_ = "Exported Master WAV: " + p.filename().string();
                    } else {
                        statusBanner_ = "Export failed: " + err;
                    }
                }
            }
            if (ImGui::MenuItem("Export All Instrument Stems (WAV)...")) {
                auto p = saveFileDialog(L"Stem Base WAV (*.wav)\0*.wav\0", L"wav", L"Choose Folder for Stems");
                if (!p.empty()) {
                    std::string err;
                    const auto stemDir = p.parent_path() / (p.stem().string() + "_stems");
                    std::lock_guard guard(renderGate_);
                    if (sequencer::OfflineWavExporter::exportAllStems(project_, stemDir, 4.0, 48000.0, false, err)) {
                        statusBanner_ = "Exported stems to: " + stemDir.string();
                    } else {
                        statusBanner_ = "Stem export failed: " + err;
                    }
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Reset Starter Template")) {
                project_.initializeDefaultTemplate();
                statusBanner_ = "Loaded clean starter template.";
            }
            if (ImGui::MenuItem("Rescan VST3 Plugins")) {
                rescanVst3Plugins();
                statusBanner_ = "Found " + std::to_string(discoveredVst3s_.size()) + " VST3 module(s).";
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            const std::string undoTxt = "Undo " + project_.history().nextUndoLabel();
            const std::string redoTxt = "Redo " + project_.history().nextRedoLabel();
            if (ImGui::MenuItem(undoTxt.c_str(), "Ctrl+Z", false, project_.history().canUndo())) {
                project_.history().undo();
            }
            if (ImGui::MenuItem(redoTxt.c_str(), "Ctrl+Y", false, project_.history().canRedo())) {
                project_.history().redo();
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Audio Driver")) {
            if (ImGui::MenuItem("WASAPI Shared (Event-Driven)", nullptr, activeDriver_ == ActiveDriverKind::WasapiShared)) {
                initializeAudio(engine::WasapiMode::Shared);
            }
            if (ImGui::MenuItem("WASAPI Exclusive (Sub-5ms Low-Latency)", nullptr, activeDriver_ == ActiveDriverKind::WasapiExclusive)) {
                initializeAudio(engine::WasapiMode::Exclusive);
            }
            ImGui::Separator();
            if (asioDrivers_.empty()) {
                ImGui::MenuItem("No ASIO drivers registered in Windows", nullptr, false, false);
            } else {
                for (std::size_t i = 0; i < asioDrivers_.size(); ++i) {
                    const bool active = (activeDriver_ == ActiveDriverKind::Asio && selectedAsioIndex_ == static_cast<int>(i));
                    if (ImGui::MenuItem(("ASIO: " + asioDrivers_[i].name).c_str(), nullptr, active)) {
                        switchToAsioDriver(i);
                    }
                }
                if (activeDriver_ == ActiveDriverKind::Asio && ImGui::MenuItem("Open ASIO Control Panel...")) {
                    asioBackend_.openControlPanel();
                }
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("MIDI Input")) {
            if (midiDevices_.empty()) {
                ImGui::MenuItem("No WinMM MIDI controllers detected", nullptr, false, false);
            } else {
                for (int i = 0; i < static_cast<int>(midiDevices_.size()); ++i) {
                    const bool active = (selectedMidiDevice_ == i);
                    if (ImGui::MenuItem(midiDevices_[i].c_str(), nullptr, active)) {
                        if (project_.midiInput().openDevice(static_cast<uint32_t>(i))) {
                            selectedMidiDevice_ = i;
                            statusBanner_ = "Connected MIDI controller: " + midiDevices_[i];
                        }
                    }
                }
            }
            ImGui::EndMenu();
        }

        ImGui::Separator();

        // Transport Play / Stop / Record
        const bool playing = project_.transport().isPlaying();
        if (playing) ImGui::PushStyleColor(ImGuiCol_Button, ThemePalette::kAmberActive);
        if (ImGui::Button(playing ? "PAUSE" : "PLAY", ImVec2(60.0f, 0.0f))) {
            project_.transport().setPlaying(!playing);
        }
        if (playing) ImGui::PopStyleColor();

        if (ImGui::Button("STOP", ImVec2(50.0f, 0.0f))) {
            project_.transport().setPlaying(false);
            project_.transport().seekTick(0.0);
        }

        if (recordingActive_) ImGui::PushStyleColor(ImGuiCol_Button, ThemePalette::kCrimsonClip);
        if (ImGui::Button(recordingActive_ ? "STOP REC" : "REC", ImVec2(recordingActive_ ? 74.0f : 44.0f, 0.0f))) {
            toggleRecording();
        }
        if (recordingActive_) ImGui::PopStyleColor();

        const bool isMotif = (project_.playbackMode() == sequencer::PlaybackMode::Motif);
        if (ImGui::Button(isMotif ? "MODE: MOTIF" : "MODE: STAGE", ImVec2(102.0f, 0.0f))) {
            project_.setPlaybackMode(isMotif ? sequencer::PlaybackMode::Stage
                                             : sequencer::PlaybackMode::Motif);
            project_.transport().seekTick(0.0);
        }

        float bpm = static_cast<float>(project_.transport().bpm());
        ImGui::SetNextItemWidth(80.0f);
        if (ImGui::DragFloat("##BPM", &bpm, 0.25f, 40.0f, 300.0f, "%.1f BPM")) {
            project_.transport().setBpm(static_cast<double>(bpm));
        }

        const double tick = project_.transport().currentTick();
        const int bar  = static_cast<int>(tick / (engine::Transport::kPpq * 4.0)) + 1;
        const int beat = static_cast<int>(std::fmod(tick, engine::Transport::kPpq * 4.0) / engine::Transport::kPpq) + 1;
        const int sub  = static_cast<int>(std::fmod(tick, engine::Transport::kPpq) / (engine::Transport::kPpq / 4.0)) + 1;
        ImGui::TextColored(ImColor(ThemePalette::kCyanAccent).Value, " %03d:%d:%d ", bar, beat, sub);

        ImGui::BeginDisabled(!project_.history().canUndo());
        if (ImGui::Button("Undo")) project_.history().undo();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!project_.history().canRedo());
        if (ImGui::Button("Redo")) project_.history().redo();
        ImGui::EndDisabled();

        // Optional Support Project button
        const float donateWidth = 138.0f;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > donateWidth + 8.0f) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - donateWidth);
        }
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.52f, 0.05f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.96f, 0.62f, 0.04f, 1.00f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.08f, 0.09f, 0.11f, 1.00f));
        if (ImGui::Button("Support Project", ImVec2(donateWidth, 0.0f))) {
            openExternalUrl(kDonationUrl);
            statusBanner_ = "Opened optional support page in default browser.";
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Optional donation: %s", kDonationUrl);
        }
        ImGui::PopStyleColor(3);

        ImGui::EndMenuBar();
    }
}

void SoundroomApp::renderAssetVault() {
    ImGui::Begin("Asset Vault");

    if (ImGui::CollapsingHeader("PrGt Native Instruments", ImGuiTreeNodeFlags_DefaultOpen)) {
        auto spawnButton = [&](const char* label, const char* payloadTag, auto factoryFn) {
            ImGui::Button(label, ImVec2(-1.0f, 0.0f));
            if (ImGui::IsItemClicked(0)) {
                auto plugin = factoryFn();
                {
                    std::lock_guard<std::mutex> lock(project_.mutex());
                    plugin->prepare(project_.transport().sampleRate(), engine::kMaxBlockSize);
                    sequencer::InstrumentSlot slot{};
                    const uint32_t newId = static_cast<uint32_t>(project_.instruments().size());
                    slot.id           = newId;
                    slot.name         = plugin->displayName();
                    slot.stripIndex   = std::min<uint32_t>(newId + 1, mixer::ConsoleDeck::kNumStrips - 1);
                    slot.defaultPitch = 60;
                    slot.plugin       = plugin;
                    project_.instruments().push_back(std::move(slot));
                    for (auto& m : project_.motifs()) m.ensurePulseRow(newId, 60);
                }
                project_.publishAudioSnapshot();
                statusBanner_ = "Added native instrument: " + plugin->displayName();
            }
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("PRGT_NATIVE_INST", payloadTag, std::strlen(payloadTag) + 1);
                ImGui::Text("Drop onto Instrument Bay: %s", label);
                ImGui::EndDragDropSource();
            }
        };

        spawnButton("+ PrGt SubSynth (Poly)", "subsynth",
                    []() { return std::make_shared<host::SubSynthPlugin>(); });
        spawnButton("+ PrGt Sampler (WAV)", "sampler",
                    []() { return std::make_shared<host::PrGtSamplerPlugin>(); });
        spawnButton("+ PrGt Kick", "kick",
                    []() { return std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Kick); });
        spawnButton("+ PrGt Snare", "snare",
                    []() { return std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Snare); });
        spawnButton("+ PrGt HiHat", "hat",
                    []() { return std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::ClosedHat); });
    }

    if (ImGui::CollapsingHeader("Motifs, Curves & Audio Clips", ImGuiTreeNodeFlags_DefaultOpen)) {
        std::lock_guard<std::mutex> lock(project_.mutex());
        for (const auto& m : project_.motifs()) {
            ImGui::Selectable(m.name.c_str());
            if (ImGui::BeginDragDropSource()) {
                const uint32_t id = m.id;
                ImGui::SetDragDropPayload("PRGT_MOTIF_ID", &id, sizeof(id));
                ImGui::Text("Place Motif: %s", m.name.c_str());
                ImGui::EndDragDropSource();
            }
        }
        for (const auto& c : project_.curves()) {
            ImGui::Selectable(c.name.c_str());
            if (ImGui::BeginDragDropSource()) {
                const uint32_t id = c.id;
                ImGui::SetDragDropPayload("PRGT_CURVE_ID", &id, sizeof(id));
                ImGui::Text("Place Curve: %s", c.name.c_str());
                ImGui::EndDragDropSource();
            }
        }
        for (const auto& a : project_.audioClips()) {
            ImGui::Selectable(("[WAV] " + a.name).c_str());
            if (ImGui::BeginDragDropSource()) {
                const uint32_t id = a.id;
                ImGui::SetDragDropPayload("PRGT_AUDIO_ID", &id, sizeof(id));
                ImGui::Text("Place Audio Clip: %s", a.name.c_str());
                ImGui::EndDragDropSource();
            }
        }
    }

    if (ImGui::CollapsingHeader("VST3 Modules (Windows x64)", ImGuiTreeNodeFlags_DefaultOpen)) {
        char pathBuf[260]{};
        std::snprintf(pathBuf, sizeof(pathBuf), "%s", customVst3Dir_.c_str());
        ImGui::SetNextItemWidth(-64.0f);
        if (ImGui::InputText("##VstDir", pathBuf, sizeof(pathBuf))) {
            customVst3Dir_ = pathBuf;
        }
        ImGui::SameLine();
        if (ImGui::Button("Scan")) {
            rescanVst3Plugins();
        }

        if (discoveredVst3s_.empty()) {
            ImGui::TextWrapped("No .vst3 modules found in scan folders. Add a folder (e.g. D:\\VST3) and click Scan.");
        } else {
            for (std::size_t i = 0; i < discoveredVst3s_.size(); ++i) {
                const auto& desc = discoveredVst3s_[i];
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(desc.pluginName.c_str())) {
                    addVst3InstrumentFromPath(desc.binaryPath);
                }
                if (ImGui::BeginDragDropSource()) {
                    const std::string p = desc.binaryPath.string();
                    ImGui::SetDragDropPayload("PRGT_VST3_PATH", p.c_str(), p.size() + 1);
                    ImGui::Text("Load VST3: %s", desc.pluginName.c_str());
                    ImGui::EndDragDropSource();
                }
                ImGui::PopID();
            }
        }
    }

    ImGui::End();
}

void SoundroomApp::renderInstrumentBay() {
    ImGui::Begin("Instrument Bay & Pulse Grid");

    const uint32_t motifIdx = project_.activeMotifIndex();
    const double curTick = project_.transport().currentTick();
    const uint32_t activeStep = static_cast<uint32_t>(
        std::fmod(curTick, engine::Transport::kPpq * 4.0) / (engine::Transport::kPpq / 4.0));

    struct PendingToggle { uint32_t instIdx; uint32_t stepIdx; };
    std::vector<PendingToggle> pendingToggles;
    bool snapshotDirty = false;
    int newSelectedInst = -1;

    {
        std::lock_guard<std::mutex> lock(project_.mutex());
        if (motifIdx < project_.motifs().size()) {
            auto& motif = project_.motifs()[motifIdx];
            ImGui::Text("Active Motif: %s", motif.name.c_str());
            ImGui::Separator();

            for (uint32_t i = 0; i < project_.instruments().size(); ++i) {
                auto& inst = project_.instruments()[i];
                auto& row  = motif.ensurePulseRow(i, inst.defaultPitch);
                ImGui::PushID(static_cast<int>(i));

                if (inst.muted) ImGui::PushStyleColor(ImGuiCol_Button, ThemePalette::kCrimsonClip);
                if (ImGui::Button("M", ImVec2(24.0f, 24.0f))) { inst.muted = !inst.muted; snapshotDirty = true; }
                if (inst.muted) ImGui::PopStyleColor();
                ImGui::SameLine();

                int stripVal = static_cast<int>(inst.stripIndex);
                ImGui::SetNextItemWidth(42.0f);
                if (ImGui::DragInt("##Strip", &stripVal, 0.2f, 1, 64, "S%d")) {
                    inst.stripIndex = static_cast<uint32_t>(std::clamp(stripVal, 1, 64));
                    snapshotDirty = true;
                }
                ImGui::SameLine();

                const bool selected = (project_.selectedInstrumentIndex() == i);
                if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ThemePalette::kCyanAccent);
                if (selected) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(15, 18, 22, 255));
                if (ImGui::Button(inst.name.c_str(), ImVec2(108.0f, 24.0f))) {
                    newSelectedInst = static_cast<int>(i);
                    project_.midiInput().injectEvent(
                        engine::MidiEvent::makeNoteOn(0, 0, inst.defaultPitch, 105));
                }
                if (selected) ImGui::PopStyleColor(2);
                ImGui::SameLine();

                for (uint32_t s = 0; s < row.stepCount; ++s) {
                    if (s > 0) ImGui::SameLine(0.0f, (s % 4 == 0) ? 9.0f : 3.0f);
                    const bool on = (s < row.stepVelocities.size() && row.stepVelocities[s] > 0);
                    const bool isNow = project_.transport().isPlaying() && (s == activeStep);

                    ImU32 col = on ? ThemePalette::kAmberActive : ThemePalette::kBgElevated;
                    if (isNow) col = on ? ThemePalette::kCyanAccent : IM_COL32(55, 65, 81, 255);

                    ImGui::PushID(static_cast<int>(s));
                    ImGui::PushStyleColor(ImGuiCol_Button, col);
                    if (ImGui::Button("##step", ImVec2(22.0f, 24.0f))) {
                        pendingToggles.push_back({ i, s });
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }

                ImGui::PopID();
            }

            // Selected Instrument Parameter Controls + VST3 Native GUI Editor Button + Sampler WAV Loader
            ImGui::Separator();
            const uint32_t sel = project_.selectedInstrumentIndex();
            if (sel < project_.instruments().size() && project_.instruments()[sel].plugin) {
                auto& plug = *project_.instruments()[sel].plugin;
                ImGui::TextColored(ImColor(ThemePalette::kAmberActive).Value,
                                   "Selected Synth Controls: %s", plug.displayName().c_str());

                if (plug.hasEditorWindow()) {
                    ImGui::SameLine();
                    if (ImGui::Button("Open VST3 GUI")) {
                        if (!plug.openEditorWindow(mainHwnd_)) {
                            statusBanner_ = "VST3 plugin does not expose a Win32 HWND IPlugView.";
                        }
                    }
                }
                if (auto* smp = dynamic_cast<host::PrGtSamplerPlugin*>(&plug)) {
                    ImGui::SameLine();
                    if (ImGui::Button("Load WAV...")) {
                        auto p = openFileDialog(L"WAV Audio (*.wav)\0*.wav\0", L"Load WAV into PrGt Sampler");
                        if (!p.empty()) {
                            std::string err;
                            if (smp->loadSampleFromFile(p, err)) {
                                project_.instruments()[sel].sourcePath = p.string();
                                project_.instruments()[sel].name = p.stem().string();
                                snapshotDirty = true;
                                statusBanner_ = "Loaded sample: " + p.filename().string();
                            } else {
                                statusBanner_ = "WAV error: " + err;
                            }
                        }
                    }
                }

                const uint32_t pCount = std::min<uint32_t>(plug.parameterCount(), 12);
                for (uint32_t p = 0; p < pCount; ++p) {
                    if (p > 0 && (p % 4) != 0) ImGui::SameLine();
                    float val = plug.getParameter(p);
                    ImGui::SetNextItemWidth(115.0f);
                    ImGui::PushID(static_cast<int>(p));
                    if (ImGui::SliderFloat(plug.parameterName(p).c_str(), &val, 0.0f, 1.0f)) {
                        plug.setParameter(p, val);
                    }
                    ImGui::PopID();
                }
            }
        }
    }

    if (newSelectedInst >= 0) {
        project_.setSelectedInstrumentIndex(static_cast<uint32_t>(newSelectedInst));
    } else if (snapshotDirty) {
        project_.publishAudioSnapshot();
    }

    for (const auto& t : pendingToggles) {
        project_.togglePulseStepUndoable(motifIdx, t.instIdx, t.stepIdx);
    }

    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, 24.0f));
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("PRGT_VST3_PATH")) {
            std::filesystem::path vstPath(static_cast<const char*>(payload->Data));
            addVst3InstrumentFromPath(vstPath);
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("PRGT_NATIVE_INST")) {
            const char* tag = static_cast<const char*>(payload->Data);
            std::shared_ptr<host::INativePlugin> plug;
            if (std::strcmp(tag, "subsynth") == 0) plug = std::make_shared<host::SubSynthPlugin>();
            else if (std::strcmp(tag, "sampler") == 0) plug = std::make_shared<host::PrGtSamplerPlugin>();
            else if (std::strcmp(tag, "kick") == 0) plug = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Kick);
            else if (std::strcmp(tag, "snare") == 0) plug = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Snare);
            else plug = std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::ClosedHat);

            {
                std::lock_guard<std::mutex> lock(project_.mutex());
                plug->prepare(project_.transport().sampleRate(), engine::kMaxBlockSize);
                sequencer::InstrumentSlot slot{};
                const uint32_t newId = static_cast<uint32_t>(project_.instruments().size());
                slot.id = newId;
                slot.name = plug->displayName();
                slot.stripIndex = std::min<uint32_t>(newId + 1, mixer::ConsoleDeck::kNumStrips - 1);
                slot.plugin = plug;
                project_.instruments().push_back(std::move(slot));
                for (auto& m : project_.motifs()) m.ensurePulseRow(newId, 60);
            }
            project_.publishAudioSnapshot();
        }
        ImGui::EndDragDropTarget();
    }

    ImGui::End();
}

void SoundroomApp::renderNoteCanvas() {
    ImGui::Begin("Note Canvas");

    const uint32_t motifIdx = project_.activeMotifIndex();
    const uint32_t instIdx  = project_.selectedInstrumentIndex();

    ImGui::Text("Left-Click: Paint Note  |  Right-Click Note: Delete  |  Snap:");
    ImGui::SameLine();
    if (ImGui::RadioButton("1/4", noteCanvasSnapDiv_ == 1)) noteCanvasSnapDiv_ = 1;
    ImGui::SameLine();
    if (ImGui::RadioButton("1/8", noteCanvasSnapDiv_ == 2)) noteCanvasSnapDiv_ = 2;
    ImGui::SameLine();
    if (ImGui::RadioButton("1/16", noteCanvasSnapDiv_ == 4)) noteCanvasSnapDiv_ = 4;

    constexpr int kMinPitch = 36;
    constexpr int kMaxPitch = 72;
    constexpr int kRows = kMaxPitch - kMinPitch + 1;
    constexpr float kKeyWidth = 44.0f;
    constexpr float kRowHeight = 16.0f;
    constexpr float kPxPerBeat = 140.0f;
    constexpr float kTotalBeats = 4.0f;

    const float gridWidth = kPxPerBeat * kTotalBeats;
    const float canvasHeight = kRows * kRowHeight;

    bool wantAdd = false;
    uint8_t addPitch = 60;
    double addStartTick = 0.0;
    double addDurTicks = 240.0;
    uint64_t wantDeleteId = 0;

    ImGui::BeginChild("NoteCanvasScroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (int r = 0; r < kRows; ++r) {
        const uint8_t pitch = static_cast<uint8_t>(kMaxPitch - r);
        const float y0 = origin.y + r * kRowHeight;
        const float y1 = y0 + kRowHeight;
        const bool black = isBlackKey(pitch);

        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + kKeyWidth, y1),
                          black ? IM_COL32(28, 32, 40, 255) : IM_COL32(215, 222, 232, 255));
        dl->AddLine(ImVec2(origin.x, y1), ImVec2(origin.x + kKeyWidth, y1), ThemePalette::kBorderSubtle);
        if (pitch % 12 == 0) {
            dl->AddText(ImVec2(origin.x + 6.0f, y0 + 1.0f), IM_COL32(15, 18, 22, 255), midiNoteName(pitch).c_str());
        }

        dl->AddRectFilled(ImVec2(origin.x + kKeyWidth, y0), ImVec2(origin.x + kKeyWidth + gridWidth, y1),
                          black ? IM_COL32(20, 23, 29, 255) : IM_COL32(26, 30, 38, 255));
        dl->AddLine(ImVec2(origin.x + kKeyWidth, y1), ImVec2(origin.x + kKeyWidth + gridWidth, y1),
                    ThemePalette::kGridLineSub);
    }

    const int totalSubs = static_cast<int>(kTotalBeats) * static_cast<int>(noteCanvasSnapDiv_);
    const float subWidth = kPxPerBeat / static_cast<float>(noteCanvasSnapDiv_);
    for (int s = 0; s <= totalSubs; ++s) {
        const float x = origin.x + kKeyWidth + s * subWidth;
        const bool isBeat = (s % static_cast<int>(noteCanvasSnapDiv_)) == 0;
        dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + canvasHeight),
                    isBeat ? ThemePalette::kGridLineBeat : ThemePalette::kGridLineSub,
                    isBeat ? 1.5f : 1.0f);
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x + kKeyWidth, origin.y));
    ImGui::InvisibleButton("NoteGridInteract", ImVec2(gridWidth, canvasHeight));
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    {
        std::lock_guard<std::mutex> lock(project_.mutex());
        if (motifIdx < project_.motifs().size()) {
            const auto& notes = project_.motifs()[motifIdx].notes;
            for (const auto& n : notes) {
                if (n.instrumentIndex != instIdx) continue;
                if (n.pitch < kMinPitch || n.pitch > kMaxPitch) continue;

                const int row = kMaxPitch - n.pitch;
                const float x0 = origin.x + kKeyWidth + static_cast<float>(n.startTick / engine::Transport::kPpq) * kPxPerBeat;
                const float x1 = x0 + static_cast<float>(n.durationTicks / engine::Transport::kPpq) * kPxPerBeat;
                const float y0 = origin.y + row * kRowHeight + 1.0f;
                const float y1 = y0 + kRowHeight - 2.0f;

                dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), ThemePalette::kAmberActive, 3.0f);
                dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 224, 150, 200), 3.0f);

                if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
                    mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
                    wantDeleteId = n.id;
                }
            }
        }
    }

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const float relX = mouse.x - (origin.x + kKeyWidth);
        const float relY = mouse.y - origin.y;
        const int row = std::clamp(static_cast<int>(relY / kRowHeight), 0, kRows - 1);
        const int snappedSub = std::max(0, static_cast<int>(relX / subWidth));

        wantAdd      = true;
        addPitch     = static_cast<uint8_t>(kMaxPitch - row);
        addDurTicks  = engine::Transport::kPpq / static_cast<double>(noteCanvasSnapDiv_);
        addStartTick = static_cast<double>(snappedSub) * addDurTicks;
    }

    const double curBeat = std::fmod(project_.transport().currentTick(), engine::Transport::kPpq * kTotalBeats) / engine::Transport::kPpq;
    const float phX = origin.x + kKeyWidth + static_cast<float>(curBeat) * kPxPerBeat;
    dl->AddLine(ImVec2(phX, origin.y), ImVec2(phX, origin.y + canvasHeight), ThemePalette::kPlayhead, 2.0f);

    ImGui::EndChild();

    if (wantDeleteId != 0) {
        project_.removeNoteUndoable(motifIdx, wantDeleteId);
    } else if (wantAdd) {
        project_.addNoteUndoable(motifIdx, instIdx, addPitch, addStartTick, addDurTicks, 104);
    }

    ImGui::End();
}

void SoundroomApp::renderStageTimeline() {
    ImGui::Begin("Stage Timeline");
    ImGui::Text("Drag Motifs, Curves, or WAV Audio Clips from Asset Vault. Press REC in Top Bar to record live audio.");

    constexpr int kLanes = 8;
    constexpr float kLaneHeaderW = 72.0f;
    constexpr float kLaneH = 38.0f;
    constexpr float kPxPerBar = 140.0f;
    constexpr int kBars = 8;
    const float timelineW = kPxPerBar * kBars;
    const float timelineH = kLanes * kLaneH;

    uint64_t clipToRemove = 0;
    bool pendingDrop = false;
    uint32_t dropLane = 0;
    sequencer::ClipType dropType = sequencer::ClipType::MotifClip;
    uint32_t dropResId = 1;
    double dropStartTick = 0.0;

    ImGui::BeginChild("StageScroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (int l = 0; l < kLanes; ++l) {
        const float y0 = origin.y + l * kLaneH;
        const float y1 = y0 + kLaneH;
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + kLaneHeaderW, y1), ThemePalette::kBgElevated);
        char lbl[24];
        std::snprintf(lbl, sizeof(lbl), "Lane %d", l + 1);
        dl->AddText(ImVec2(origin.x + 10.0f, y0 + 11.0f), ThemePalette::kTextPrimary, lbl);
        dl->AddRectFilled(ImVec2(origin.x + kLaneHeaderW, y0), ImVec2(origin.x + kLaneHeaderW + timelineW, y1),
                          (l % 2 == 0) ? ThemePalette::kBgDeep : ThemePalette::kBgSurface);
        dl->AddLine(ImVec2(origin.x, y1), ImVec2(origin.x + kLaneHeaderW + timelineW, y1), ThemePalette::kBorderSubtle);
    }

    for (int b = 0; b <= kBars; ++b) {
        const float x = origin.x + kLaneHeaderW + b * kPxPerBar;
        dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + timelineH), ThemePalette::kGridLineBeat);
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x + kLaneHeaderW, origin.y));
    ImGui::InvisibleButton("StageDropSurface", ImVec2(timelineW, timelineH));
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    if (ImGui::BeginDragDropTarget()) {
        auto computeDrop = [&]() {
            dropLane      = static_cast<uint32_t>(std::clamp(static_cast<int>((mouse.y - origin.y) / kLaneH), 0, kLanes - 1));
            const int bar = std::max(0, static_cast<int>((mouse.x - (origin.x + kLaneHeaderW)) / kPxPerBar));
            dropStartTick = static_cast<double>(bar) * engine::Transport::kPpq * 4.0;
            pendingDrop   = true;
        };
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("PRGT_MOTIF_ID")) {
            dropResId = *static_cast<const uint32_t*>(payload->Data);
            dropType  = sequencer::ClipType::MotifClip;
            computeDrop();
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("PRGT_CURVE_ID")) {
            dropResId = *static_cast<const uint32_t*>(payload->Data);
            dropType  = sequencer::ClipType::CurveClip;
            computeDrop();
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("PRGT_AUDIO_ID")) {
            dropResId = *static_cast<const uint32_t*>(payload->Data);
            dropType  = sequencer::ClipType::AudioClip;
            computeDrop();
        }
        ImGui::EndDragDropTarget();
    }

    {
        std::lock_guard<std::mutex> lock(project_.mutex());
        for (const auto& c : project_.timeline().clips()) {
            if (c.laneIndex >= static_cast<uint32_t>(kLanes)) continue;
            const float x0 = origin.x + kLaneHeaderW + static_cast<float>(c.startTick / (engine::Transport::kPpq * 4.0)) * kPxPerBar;
            const float x1 = x0 + static_cast<float>(c.lengthTicks / (engine::Transport::kPpq * 4.0)) * kPxPerBar;
            const float y0 = origin.y + c.laneIndex * kLaneH + 3.0f;
            const float y1 = y0 + kLaneH - 6.0f;

            ImU32 fillCol = IM_COL32(217, 119, 6, 210);
            const char* label = "Motif Clip";
            if (c.type == sequencer::ClipType::CurveClip) {
                fillCol = IM_COL32(14, 116, 144, 210);
                label   = "Mod Curve";
            } else if (c.type == sequencer::ClipType::AudioClip) {
                fillCol = IM_COL32(16, 145, 105, 210);
                label   = "Audio Clip";
            }

            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fillCol, 4.0f);
            dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), ThemePalette::kTextPrimary, 4.0f);
            dl->AddText(ImVec2(x0 + 6.0f, y0 + 8.0f), ThemePalette::kTextPrimary, label);

            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
                mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
                clipToRemove = c.id;
            }
        }
    }

    const float phX = origin.x + kLaneHeaderW +
        static_cast<float>(project_.transport().currentTick() / (engine::Transport::kPpq * 4.0)) * kPxPerBar;
    dl->AddLine(ImVec2(phX, origin.y), ImVec2(phX, origin.y + timelineH), ThemePalette::kPlayhead, 2.0f);

    ImGui::EndChild();

    if (pendingDrop) {
        const double len = (dropType == sequencer::ClipType::CurveClip) ? 7680.0 : 3840.0;
        project_.addStageClipUndoable(dropLane, dropType, dropResId, dropStartTick, len);
    }
    if (clipToRemove != 0) {
        {
            std::lock_guard<std::mutex> lock(project_.mutex());
            project_.timeline().removeClip(clipToRemove);
        }
        project_.publishAudioSnapshot();
    }

    ImGui::End();
}

void SoundroomApp::renderConsoleDeck() {
    ImGui::Begin("Console Deck (Mixer)");

    std::lock_guard<std::mutex> lock(project_.mutex());
    auto& deck = project_.console();

    ImGui::BeginChild("StripRack", ImVec2(-275.0f, 0.0f), true, ImGuiWindowFlags_HorizontalScrollbar);
    constexpr uint32_t kVisibleStrips = 17;
    for (uint32_t i = 0; i < kVisibleStrips; ++i) {
        if (i > 0) ImGui::SameLine();
        auto& s = deck.strip(i);
        ImGui::PushID(static_cast<int>(i));

        const bool isSelected = (selectedStripIndex_ == i);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, isSelected ? IM_COL32(34, 42, 54, 255) : ThemePalette::kBgSurface);
        ImGui::BeginChild("StripCol", ImVec2(64.0f, 210.0f), true);

        if (ImGui::Selectable(s.name.c_str(), isSelected, 0, ImVec2(50.0f, 18.0f))) {
            selectedStripIndex_ = i;
        }

        if (s.muted) ImGui::PushStyleColor(ImGuiCol_Button, ThemePalette::kCrimsonClip);
        if (ImGui::Button("M", ImVec2(22.0f, 20.0f))) s.muted = !s.muted;
        if (s.muted) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
        if (s.solo) ImGui::PushStyleColor(ImGuiCol_Button, ThemePalette::kAmberActive);
        if (ImGui::Button("S", ImVec2(22.0f, 20.0f))) s.solo = !s.solo;
        if (s.solo) ImGui::PopStyleColor();

        ImGui::VSliderFloat("##Fader", ImVec2(20.0f, 118.0f), &s.gain, 0.0f, 1.35f, "");
        ImGui::SameLine(0.0f, 6.0f);
        const ImVec2 meterPos = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        drawVerticalMeter(dl, meterPos, ImVec2(8.0f, 118.0f), s.peakL.load(std::memory_order_relaxed));
        drawVerticalMeter(dl, ImVec2(meterPos.x + 10.0f, meterPos.y), ImVec2(8.0f, 118.0f), s.peakR.load(std::memory_order_relaxed));
        ImGui::Dummy(ImVec2(20.0f, 118.0f));

        ImGui::SetNextItemWidth(48.0f);
        ImGui::SliderFloat("##Pan", &s.pan, -1.0f, 1.0f, "P%.1f");

        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("StripInspector", ImVec2(0.0f, 0.0f), true);
    auto& sel = deck.strip(selectedStripIndex_);
    ImGui::TextColored(ImColor(ThemePalette::kAmberActive).Value, "Inspector: %s (Strip %u)",
                       sel.name.c_str(), sel.index);
    ImGui::Separator();

    auto eqP = sel.eq.params();
    bool eqChanged = false;
    eqChanged |= ImGui::Checkbox("3-Band Strip EQ", &eqP.enabled);
    eqChanged |= ImGui::SliderFloat("Low dB",  &eqP.lowGainDb,  -12.0f, 12.0f);
    eqChanged |= ImGui::SliderFloat("Mid dB",  &eqP.midGainDb,  -12.0f, 12.0f);
    eqChanged |= ImGui::SliderFloat("High dB", &eqP.highGainDb, -12.0f, 12.0f);
    if (eqChanged) sel.eq.setParams(eqP);

    ImGui::Separator();

    auto scP = sel.comp.params();
    bool scChanged = false;
    scChanged |= ImGui::Checkbox("Compressor", &scP.enabled);
    ImGui::SameLine();
    scChanged |= ImGui::Checkbox("Ext Key", &scP.useExternalKey);
    scChanged |= ImGui::SliderFloat("Thresh dB", &scP.thresholdDb, -42.0f, 0.0f);
    scChanged |= ImGui::SliderFloat("Ratio",     &scP.ratio, 1.0f, 16.0f);
    if (scChanged) sel.comp.setParams(scP);
    ImGui::Text("Gain Reduction: -%.1f dB", sel.comp.gainReductionDb());

    ImGui::Separator();

    ImGui::Text("Insert FX Slots:");
    if (ImGui::Button("+ Signal Loom")) {
        auto fx = std::make_shared<mixer::SignalLoomEffect>();
        fx->prepare(project_.transport().sampleRate());
        sel.inserts[0] = fx;
    }
    ImGui::SameLine();
    if (ImGui::Button("+ EchoTap")) {
        auto fx = std::make_shared<mixer::StereoDelayEffect>();
        fx->prepare(project_.transport().sampleRate());
        sel.inserts[1] = fx;
    }
    if (ImGui::Button("+ WarmDrive")) {
        auto fx = std::make_shared<mixer::WarmDriveEffect>();
        fx->prepare(project_.transport().sampleRate());
        sel.inserts[2] = fx;
    }
    for (std::size_t slot = 0; slot < 4; ++slot) {
        if (sel.inserts[slot]) {
            ImGui::PushID(static_cast<int>(slot));
            bool active = !sel.inserts[slot]->bypassed;
            if (ImGui::Checkbox(sel.inserts[slot]->name(), &active)) {
                sel.inserts[slot]->bypassed = !active;
            }
            ImGui::PopID();
        }
    }

    ImGui::EndChild();
    ImGui::End();
}

void SoundroomApp::renderSignalLoomWindow() {
    ImGui::Begin("Signal Loom (Modular FX Router)");

    std::lock_guard<std::mutex> lock(project_.mutex());
    auto& strip = project_.console().strip(selectedStripIndex_);
    std::shared_ptr<mixer::SignalLoomEffect> loom;
    for (auto& fx : strip.inserts) {
        if (auto cast = std::dynamic_pointer_cast<mixer::SignalLoomEffect>(fx)) {
            loom = cast;
            break;
        }
    }

    if (!loom) {
        ImGui::TextWrapped("Strip %u (%s) has no Signal Loom loaded.", strip.index, strip.name.c_str());
        if (ImGui::Button("Insert Signal Loom on Selected Strip")) {
            auto fx = std::make_shared<mixer::SignalLoomEffect>();
            fx->prepare(project_.transport().sampleRate());
            strip.inserts[0] = fx;
        }
        ImGui::End();
        return;
    }

    ImGui::TextColored(ImColor(ThemePalette::kCyanAccent).Value,
                       "Modular Graph on Strip %u (%s) — %zu Nodes, %zu Cables",
                       strip.index, strip.name.c_str(), loom->nodes().size(), loom->edges().size());

    if (ImGui::Button("+ Drive Node")) {
        loom->addNode(mixer::LoomNodeKind::WarmDrive, "WarmDrive", 180.0f, 130.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Echo Node")) {
        loom->addNode(mixer::LoomNodeKind::EchoTap, "EchoTap", 320.0f, 130.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Tone Shelf")) {
        loom->addNode(mixer::LoomNodeKind::ToneShelf, "ToneShelf", 250.0f, 180.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset Patch")) {
        loom->resetToParallelStarterPatch();
        loom->prepare(project_.transport().sampleRate());
    }

    // Visual Node Canvas
    ImGui::BeginChild("LoomCanvas", ImVec2(0.0f, 220.0f), true);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    constexpr float kNodeW = 112.0f;
    constexpr float kNodeH = 44.0f;

    // Draw Bezier patch cables
    for (const auto& edge : loom->edges()) {
        if (edge.fromNode >= loom->nodes().size() || edge.toNode >= loom->nodes().size()) continue;
        const auto& a = loom->nodes()[edge.fromNode];
        const auto& b = loom->nodes()[edge.toNode];
        const ImVec2 p0(origin.x + a.posX + kNodeW, origin.y + a.posY + kNodeH * 0.5f);
        const ImVec2 p3(origin.x + b.posX,          origin.y + b.posY + kNodeH * 0.5f);
        const ImVec2 p1(p0.x + 48.0f, p0.y);
        const ImVec2 p2(p3.x - 48.0f, p3.y);
        dl->AddBezierCubic(p0, p1, p2, p3, ThemePalette::kAmberActive, 2.2f);
    }

    // Draw nodes
    for (const auto& n : loom->nodes()) {
        const ImVec2 pMin(origin.x + n.posX, origin.y + n.posY);
        const ImVec2 pMax(pMin.x + kNodeW, pMin.y + kNodeH);
        const ImU32 fill = (n.kind == mixer::LoomNodeKind::Input || n.kind == mixer::LoomNodeKind::Output)
                         ? IM_COL32(20, 90, 120, 235)
                         : ThemePalette::kBgElevated;
        dl->AddRectFilled(pMin, pMax, fill, 6.0f);
        dl->AddRect(pMin, pMax, ThemePalette::kCyanAccent, 6.0f, 0, 1.4f);
        char txt[64];
        std::snprintf(txt, sizeof(txt), "#%u %s", n.id, n.label.c_str());
        dl->AddText(ImVec2(pMin.x + 8.0f, pMin.y + 13.0f), ThemePalette::kTextPrimary, txt);
    }
    ImGui::EndChild();

    // Quick Patch Cable Connector + Per-Node Parameter Sliders
    const int maxId = static_cast<int>(loom->nodes().size()) - 1;
    ImGui::SetNextItemWidth(70.0f); ImGui::InputInt("From#", &loomConnectFrom_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70.0f); ImGui::InputInt("To#", &loomConnectTo_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(85.0f); ImGui::SliderFloat("Gain", &loomConnectGain_, 0.0f, 1.5f);
    ImGui::SameLine();
    loomConnectFrom_ = std::clamp(loomConnectFrom_, 0, maxId);
    loomConnectTo_   = std::clamp(loomConnectTo_,   0, maxId);
    if (ImGui::Button("Connect")) {
        if (!loom->connect(static_cast<uint32_t>(loomConnectFrom_),
                           static_cast<uint32_t>(loomConnectTo_), loomConnectGain_)) {
            statusBanner_ = "Signal Loom rejected cable (cycle detected).";
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Disconnect")) {
        loom->disconnect(static_cast<uint32_t>(loomConnectFrom_),
                         static_cast<uint32_t>(loomConnectTo_));
    }

    ImGui::Separator();
    for (auto& n : loom->nodes()) {
        if (n.kind == mixer::LoomNodeKind::Input || n.kind == mixer::LoomNodeKind::Output) continue;
        ImGui::PushID(static_cast<int>(n.id));
        ImGui::Text("#%u %s:", n.id, n.label.c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f); ImGui::SliderFloat("Param A", &n.paramA, 0.0f, 1.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f); ImGui::SliderFloat("Param B", &n.paramB, 0.0f, 1.0f);
        ImGui::SameLine();
        ImGui::Checkbox("Bypass", &n.bypassed);
        ImGui::PopID();
    }

    ImGui::End();
}

} // namespace prgt::ui
