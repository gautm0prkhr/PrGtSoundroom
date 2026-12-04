// File: modules/host/src/vst3_host.cpp
// Purpose: v0.3 Windows VST3 scanner, COM host, IEditController automation, state persistence & IPlugView HWND GUI
#include "prgt/host/vst3_host.hpp"

#include <windows.h>
#include <algorithm>
#include <cstring>

namespace prgt::host {

namespace {

std::filesystem::path resolveVst3Dll(const std::filesystem::path& entryPath) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(entryPath, ec)) {
        return entryPath;
    }
    const auto winDir = entryPath / "Contents" / "x86_64-win";
    if (std::filesystem::is_directory(winDir, ec)) {
        for (const auto& f : std::filesystem::directory_iterator(winDir, ec)) {
            if (f.is_regular_file(ec) && f.path().extension() == ".vst3") {
                return f.path();
            }
        }
    }
    return {};
}

std::string utf16ToUtf8(const char16_t* src) {
    if (!src || !src[0]) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, reinterpret_cast<LPCWCH>(src), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return "";
    std::string out(static_cast<std::size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, reinterpret_cast<LPCWCH>(src), -1, out.data(), len, nullptr, nullptr);
    return out;
}

LRESULT CALLBACK vst3EditorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

vst3::TResult PRGT_VST3_CALL Vst3PluginInstance::EditorPlugFrame::resizeView(
    vst3::IPlugView* view, vst3::ViewRect* newSize) {
    if (!hwnd_ || !newSize) return vst3::kResultFalse;
    RECT rc{ 0, 0, newSize->width(), newSize->height() };
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    SetWindowPos(static_cast<HWND>(hwnd_), nullptr, 0, 0,
                 rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
    if (view) view->onSize(newSize);
    return vst3::kResultOk;
}

std::vector<std::filesystem::path> Vst3Scanner::defaultSearchPaths() {
    std::vector<std::filesystem::path> paths;
    paths.emplace_back(R"(C:\Program Files\Common Files\VST3)");
    return paths;
}

std::vector<Vst3PluginDescriptor> Vst3Scanner::scanDirectories(
    const std::vector<std::filesystem::path>& roots) {
    std::vector<Vst3PluginDescriptor> results;
    std::error_code ec;

    for (const auto& root : roots) {
        if (!std::filesystem::exists(root, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (entry.path().extension() != ".vst3") continue;
            const auto binary = resolveVst3Dll(entry.path());
            if (binary.empty()) continue;

            Vst3PluginDescriptor desc{};
            desc.binaryPath = binary;
            desc.pluginName = entry.path().stem().string();
            desc.vendor     = "External VST3";
            desc.category   = "Audio Module Class";
            results.push_back(std::move(desc));
        }
    }
    return results;
}

Vst3PluginInstance::~Vst3PluginInstance() {
    unload();
}

bool Vst3PluginInstance::load(const std::filesystem::path& vst3BinaryPath, std::string& outError) {
    unload();

    const auto binary = resolveVst3Dll(vst3BinaryPath);
    if (binary.empty()) {
        outError = "Could not locate x86_64 Windows VST3 binary.";
        return false;
    }

    HMODULE mod = LoadLibraryW(binary.c_str());
    if (!mod) {
        outError = "Win32 LoadLibraryW failed for VST3 module.";
        return false;
    }
    moduleHandle_ = mod;
    loadedPath_   = binary;

    if (auto initDll = reinterpret_cast<vst3::InitDllProc>(GetProcAddress(mod, "InitDll"))) {
        if (!initDll()) {
            outError = "VST3 InitDll() returned false.";
            unload();
            return false;
        }
    }

    auto getFactory = reinterpret_cast<vst3::GetFactoryProc>(GetProcAddress(mod, "GetPluginFactory"));
    if (!getFactory) {
        outError = "Missing GetPluginFactory export in VST3 DLL.";
        unload();
        return false;
    }

    factory_ = getFactory();
    if (!factory_) {
        outError = "GetPluginFactory returned nullptr.";
        unload();
        return false;
    }

    const int32_t classCount = factory_->countClasses();
    vst3::PClassInfo chosenInfo{};
    bool foundAudioClass = false;

    for (int32_t i = 0; i < classCount; ++i) {
        vst3::PClassInfo ci{};
        if (factory_->getClassInfo(i, &ci) == vst3::kResultOk) {
            if (std::strcmp(ci.category, "Audio Module Class") == 0) {
                chosenInfo = ci;
                foundAudioClass = true;
                break;
            }
        }
    }

    if (!foundAudioClass) {
        outError = "VST3 factory contains no Audio Module Class.";
        unload();
        return false;
    }

    void* compObj = nullptr;
    if (factory_->createInstance(chosenInfo.cid, vst3::kIComponentIID, &compObj) != vst3::kResultOk || !compObj) {
        outError = "Failed to instantiate VST3 IComponent.";
        unload();
        return false;
    }
    component_ = static_cast<vst3::IComponent*>(compObj);

    if (component_->initialize(&hostContext_) != vst3::kResultOk) {
        outError = "VST3 IComponent::initialize failed.";
        unload();
        return false;
    }

    void* procObj = nullptr;
    if (component_->queryInterface(vst3::kIAudioProcessorIID, &procObj) != vst3::kResultOk || !procObj) {
        outError = "VST3 component does not expose IAudioProcessor.";
        unload();
        return false;
    }
    processor_ = static_cast<vst3::IAudioProcessor*>(procObj);

    // v0.3: Bind IEditController (single-component or split controller class)
    void* ctrlObj = nullptr;
    if (component_->queryInterface(vst3::kIEditControllerIID, &ctrlObj) == vst3::kResultOk && ctrlObj) {
        controller_ = static_cast<vst3::IEditController*>(ctrlObj);
        controllerIsSeparate_ = false;
    } else {
        vst3::TUID ctrlCid{};
        if (component_->getControllerClassId(ctrlCid) == vst3::kResultOk) {
            if (factory_->createInstance(ctrlCid, vst3::kIEditControllerIID, &ctrlObj) == vst3::kResultOk && ctrlObj) {
                controller_ = static_cast<vst3::IEditController*>(ctrlObj);
                controller_->initialize(&hostContext_);
                controllerIsSeparate_ = true;

                // Sync initial component state to controller
                vst3::MemoryBStream syncStream;
                if (component_->getState(&syncStream) == vst3::kResultOk) {
                    syncStream.rewind();
                    controller_->setComponentState(&syncStream);
                }
            }
        }
    }

    // Cache parameters exposed by IEditController (capped to 32 quick-access automatable params)
    cachedParams_.clear();
    if (controller_) {
        const int32_t total = std::min<int32_t>(controller_->getParameterCount(), 32);
        for (int32_t i = 0; i < total; ++i) {
            vst3::ParameterInfo pi{};
            if (controller_->getParameterInfo(i, pi) == vst3::kResultOk) {
                CachedParam cp{};
                cp.id    = pi.id;
                cp.name  = utf16ToUtf8(pi.title);
                if (cp.name.empty()) cp.name = "Param " + std::to_string(i);
                cp.value = static_cast<float>(controller_->getParamNormalized(pi.id));
                cachedParams_.push_back(std::move(cp));
            }
        }
    }

    component_->activateBus(0, 1, 0, 1);
    component_->activateBus(1, 0, 0, 1);
    if (component_->getBusCount(0, 0) > 0) {
        component_->activateBus(0, 0, 0, 1);
    }

    name_ = chosenInfo.name[0] ? std::string(chosenInfo.name) : binary.stem().string();
    id_   = "vst3." + name_;
    isInstrument_ = (component_->getBusCount(1, 0) > 0);
    return true;
}

uint32_t Vst3PluginInstance::parameterCount() const noexcept {
    return static_cast<uint32_t>(cachedParams_.size());
}

std::string Vst3PluginInstance::parameterName(uint32_t index) const {
    return index < cachedParams_.size() ? cachedParams_[index].name : "";
}

float Vst3PluginInstance::getParameter(uint32_t index) const noexcept {
    return index < cachedParams_.size() ? cachedParams_[index].value : 0.0f;
}

void Vst3PluginInstance::setParameter(uint32_t index, float normalizedValue) noexcept {
    if (index >= cachedParams_.size()) return;
    const float clamped = std::clamp(normalizedValue, 0.0f, 1.0f);
    cachedParams_[index].value = clamped;
    if (controller_) {
        controller_->setParamNormalized(cachedParams_[index].id, static_cast<double>(clamped));
    }
    pendingParams_.push(ParamUpdate{ cachedParams_[index].id, static_cast<double>(clamped) });
}

bool Vst3PluginInstance::openEditorWindow(void* parentHwnd) {
    if (!controller_) return false;
    if (editorHwnd_) {
        ShowWindow(static_cast<HWND>(editorHwnd_), SW_SHOW);
        SetForegroundWindow(static_cast<HWND>(editorHwnd_));
        return true;
    }

    plugView_ = controller_->createView("editor");
    if (!plugView_) return false;

    if (plugView_->isPlatformTypeSupported("HWND") != vst3::kResultOk) {
        plugView_->release();
        plugView_ = nullptr;
        return false;
    }

    vst3::ViewRect rect{};
    plugView_->getSize(&rect);
    const int w = std::max<int>(300, rect.width());
    const int h = std::max<int>(200, rect.height());

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = vst3EditorWndProc;
        wc.hInstance     = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"PrGtVst3EditorHostClass";
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        RegisterClassExW(&wc);
        classRegistered = true;
    }

    RECT adj{ 0, 0, w, h };
    AdjustWindowRect(&adj, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    std::wstring title(name_.begin(), name_.end());
    title = L"PrGt VST3 Editor - " + title;

    HWND hwnd = CreateWindowExW(
        0, L"PrGtVst3EditorHostClass", title.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT,
        adj.right - adj.left, adj.bottom - adj.top,
        static_cast<HWND>(parentHwnd), nullptr, GetModuleHandleW(nullptr), nullptr);

    if (!hwnd) {
        plugView_->release();
        plugView_ = nullptr;
        return false;
    }

    editorHwnd_ = hwnd;
    plugFrame_.setHwnd(hwnd);
    plugView_->setFrame(&plugFrame_);

    if (plugView_->attached(hwnd, "HWND") != vst3::kResultOk) {
        DestroyWindow(hwnd);
        editorHwnd_ = nullptr;
        plugView_->release();
        plugView_ = nullptr;
        return false;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    return true;
}

void Vst3PluginInstance::closeEditorWindow() {
    if (plugView_) {
        plugView_->setFrame(nullptr);
        plugView_->removed();
        plugView_->release();
        plugView_ = nullptr;
    }
    if (editorHwnd_) {
        DestroyWindow(static_cast<HWND>(editorHwnd_));
        editorHwnd_ = nullptr;
    }
    plugFrame_.setHwnd(nullptr);
}

bool Vst3PluginInstance::savePresetState(std::vector<uint8_t>& outBytes) {
    if (!component_) return false;
    vst3::MemoryBStream stream;
    if (component_->getState(&stream) != vst3::kResultOk) return false;
    outBytes = stream.bytes();
    return true;
}

bool Vst3PluginInstance::loadPresetState(const std::vector<uint8_t>& bytes) {
    if (!component_ || bytes.empty()) return false;
    vst3::MemoryBStream stream(bytes);
    if (component_->setState(&stream) != vst3::kResultOk) return false;
    if (controller_) {
        stream.rewind();
        controller_->setComponentState(&stream);
        for (auto& cp : cachedParams_) {
            cp.value = static_cast<float>(controller_->getParamNormalized(cp.id));
        }
    }
    return true;
}

void Vst3PluginInstance::prepare(double sampleRate, uint32_t maxBlockSize) {
    if (!processor_ || !component_) return;

    if (processingActive_) {
        processor_->setProcessing(0);
        component_->setActive(0);
        processingActive_ = false;
    }

    vst3::ProcessSetup setup{};
    setup.processMode        = 0;
    setup.symbolicSampleSize = 0;
    setup.maxSamplesPerBlock = static_cast<vst3::int32>(std::min(maxBlockSize, engine::kMaxBlockSize));
    setup.sampleRate         = sampleRate;

    processor_->setupProcessing(setup);
    component_->setActive(1);
    processor_->setProcessing(1);
    processingActive_ = true;
}

void Vst3PluginInstance::reset() noexcept {
    if (processor_ && processingActive_) {
        processor_->setProcessing(0);
        processor_->setProcessing(1);
    }
}

void Vst3PluginInstance::process(engine::StereoBuffer& outBuffer,
                                 const engine::MidiBlock& midi,
                                 uint32_t numFrames) noexcept {
    const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);
    if (!processor_ || !processingActive_) {
        outBuffer.clear(count);
        return;
    }

    paramChanges_.clear();
    ParamUpdate upd{};
    while (pendingParams_.pop(upd)) {
        paramChanges_.push(upd.id, upd.value);
    }

    eventList_.clear();
    for (uint32_t i = 0; i < midi.count; ++i) {
        const auto& m = midi.events[i];
        vst3::Event ev{};
        ev.busIndex     = 0;
        ev.sampleOffset = static_cast<int32_t>(m.sampleOffset);
        ev.ppqPosition  = 0.0;
        ev.flags        = 0;

        if (m.type() == engine::MidiType::NoteOn && m.data2 > 0) {
            ev.type            = 0;
            ev.noteOn.channel  = m.channel();
            ev.noteOn.pitch    = m.data1;
            ev.noteOn.tuning   = 0.0f;
            ev.noteOn.velocity = static_cast<float>(m.data2) / 127.0f;
            ev.noteOn.length   = 0;
            ev.noteOn.noteId   = -1;
            eventList_.addEvent(ev);
        } else if (m.type() == engine::MidiType::NoteOff ||
                   (m.type() == engine::MidiType::NoteOn && m.data2 == 0)) {
            ev.type             = 1;
            ev.noteOff.channel  = m.channel();
            ev.noteOff.pitch    = m.data1;
            ev.noteOff.velocity = 0.0f;
            ev.noteOff.noteId   = -1;
            ev.noteOff.tuning   = 0.0f;
            eventList_.addEvent(ev);
        }
    }

    scratchInput_.copyFrom(outBuffer, count);
    outBuffer.clear(count);

    float* inPtrs[2]  = { scratchInput_.left.data(), scratchInput_.right.data() };
    float* outPtrs[2] = { outBuffer.left.data(),     outBuffer.right.data() };

    vst3::AudioBusBuffers inBus{};
    inBus.numChannels      = 2;
    inBus.silenceFlags     = 0;
    inBus.channelBuffers32 = inPtrs;

    vst3::AudioBusBuffers outBus{};
    outBus.numChannels      = 2;
    outBus.silenceFlags     = 0;
    outBus.channelBuffers32 = outPtrs;

    vst3::ProcessData data{};
    data.processMode           = 0;
    data.symbolicSampleSize    = 0;
    data.numSamples            = static_cast<vst3::int32>(count);
    data.numInputs             = isInstrument_ ? 0 : 1;
    data.numOutputs            = 1;
    data.inputs                = isInstrument_ ? nullptr : &inBus;
    data.outputs               = &outBus;
    data.inputParameterChanges = (paramChanges_.getParameterCount() > 0) ? &paramChanges_ : nullptr;
    data.inputEvents           = &eventList_;

    processor_->process(data);
}

void Vst3PluginInstance::unload() {
    closeEditorWindow();

    if (controller_) {
        if (controllerIsSeparate_) {
            controller_->terminate();
        }
        controller_->release();
        controller_ = nullptr;
        controllerIsSeparate_ = false;
    }
    if (processor_) {
        if (processingActive_) {
            processor_->setProcessing(0);
        }
        processor_->release();
        processor_ = nullptr;
    }
    if (component_) {
        if (processingActive_) {
            component_->setActive(0);
        }
        component_->terminate();
        component_->release();
        component_ = nullptr;
    }
    processingActive_ = false;

    if (factory_) {
        factory_->release();
        factory_ = nullptr;
    }
    if (moduleHandle_) {
        auto mod = reinterpret_cast<HMODULE>(moduleHandle_);
        if (auto exitDll = reinterpret_cast<vst3::ExitDllProc>(GetProcAddress(mod, "ExitDll"))) {
            exitDll();
        }
        FreeLibrary(mod);
        moduleHandle_ = nullptr;
    }
    cachedParams_.clear();
}

} // namespace prgt::host
