#include "prgt/host/vst3_host.hpp"

#include <cstring>
#include <filesystem>
#include <mutex>
#include <fstream>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

// Binary-compatible Steinberg VST 3.8 COM ABI (MIT License) for direct Windows hosting
using tresult = int32_t;
using uint32  = uint32_t;
using int32   = int32_t;
using int64   = int64_t;
using TUID    = char[16];
using FIDString = const char*;
using TBool   = uint8_t;
using ParamID = uint32_t;
using ParamValue = double;

constexpr tresult kResultOk = 0;
constexpr tresult kNoInterface = static_cast<tresult>(0x80004002L);
constexpr tresult kResultFalse = 1;

// Standard Steinberg VST3 IIDs (Windows COM little-endian layout)
constexpr uint8_t kIID_IPluginFactory[16] = {
    0xA0,0xA8,0x32,0x7A, 0xA2,0x13, 0xD3,0x11, 0x9B,0xD2,0x00,0x60,0x08,0x15,0x61,0x49
};
constexpr uint8_t kIID_IComponent[16] = {
    0xE8,0x31,0xFF,0x31, 0xF2,0xD5, 0x43,0x01, 0x92,0x8E,0xBB,0xEE,0x25,0x69,0x78,0x02
};
constexpr uint8_t kIID_IAudioProcessor[16] = {
    0x42,0x04,0x3F,0x99, 0xB7,0xDA, 0x45,0x3C, 0xA5,0x69,0xE7,0x9D,0x9A,0xAE,0xC4,0x60
};
constexpr uint8_t kIID_IEditController[16] = {
    0xDC,0xD7,0xBB,0xE3, 0x77,0x42, 0x44,0x8D, 0xA8,0x74,0xAA,0xCC,0x97,0x9C,0x75,0x9E
};

// Standard COM FUnknown base
struct FUnknown {
    virtual tresult __stdcall queryInterface(const TUID _iid, void** obj) = 0;
    virtual uint32  __stdcall addRef() = 0;
    virtual uint32  __stdcall release() = 0;
};

struct PFactoryInfo {
    char vendor[64];
    char url[256];
    char email[128];
    int32 flags;
};

struct PClassInfo {
    TUID cid;
    int32 cardinality;
    char category[32];
    char name[64];
};

struct IPluginFactory : public FUnknown {
    virtual tresult __stdcall getFactoryInfo(PFactoryInfo* info) = 0;
    virtual int32   __stdcall countClasses() = 0;
    virtual tresult __stdcall getClassInfo(int32 index, PClassInfo* info) = 0;
    virtual tresult __stdcall createInstance(FIDString cid, FIDString _iid, void** obj) = 0;
};

struct IPluginBase : public FUnknown {
    virtual tresult __stdcall initialize(FUnknown* context) = 0;
    virtual tresult __stdcall terminate() = 0;
};

struct BusInfo {
    int32 mediaType; // 0 = Audio, 1 = Event
    int32 direction; // 0 = Input, 1 = Output
    int32 channelCount;
    char16_t name[128];
    int32 busType;
    uint32 flags;
};


struct IBStream : public FUnknown {
    virtual tresult __stdcall read(void* buffer, int32 numBytes, int32* numBytesRead) = 0;
    virtual tresult __stdcall write(void* buffer, int32 numBytes, int32* numBytesWritten) = 0;
    virtual tresult __stdcall seek(int64 pos, int32 mode, int64* result) = 0;
    virtual tresult __stdcall tell(int64* pos) = 0;
};

class MemoryBStream final : public IBStream {
public:
    tresult __stdcall queryInterface(const TUID, void** obj) override { *obj = nullptr; return kNoInterface; }
    uint32  __stdcall addRef() override { return 1; }
    uint32  __stdcall release() override { return 1; }
    tresult __stdcall read(void* buffer, int32 numBytes, int32* numBytesRead) override {
        if (!buffer || numBytes < 0) return kResultFalse;
        const size_t avail = pos_ < data.size() ? (data.size() - pos_) : 0;
        const size_t toRead = (std::min)(avail, static_cast<size_t>(numBytes));
        if (toRead > 0) std::memcpy(buffer, data.data() + pos_, toRead);
        pos_ += toRead;
        if (numBytesRead) *numBytesRead = static_cast<int32>(toRead);
        return kResultOk;
    }
    tresult __stdcall write(void* buffer, int32 numBytes, int32* numBytesWritten) override {
        if (!buffer || numBytes < 0) return kResultFalse;
        const size_t endPos = pos_ + static_cast<size_t>(numBytes);
        if (endPos > data.size()) data.resize(endPos);
        if (numBytes > 0) std::memcpy(data.data() + pos_, buffer, static_cast<size_t>(numBytes));
        pos_ = endPos;
        if (numBytesWritten) *numBytesWritten = numBytes;
        return kResultOk;
    }
    tresult __stdcall seek(int64 pos, int32 mode, int64* result) override {
        int64 next = static_cast<int64>(pos_);
        if (mode == 0) next = pos;
        else if (mode == 1) next += pos;
        else if (mode == 2) next = static_cast<int64>(data.size()) + pos;
        if (next < 0) next = 0;
        pos_ = static_cast<size_t>(next);
        if (result) *result = next;
        return kResultOk;
    }
    tresult __stdcall tell(int64* pos) override {
        if (pos) *pos = static_cast<int64>(pos_);
        return kResultOk;
    }
    std::vector<uint8_t> data;
private:
    size_t pos_ = 0;
};

struct IComponent : public IPluginBase {
    virtual tresult __stdcall getControllerClassId(TUID classId) = 0;
    virtual tresult __stdcall setIoMode(int32 mode) = 0;
    virtual int32   __stdcall getBusCount(int32 type, int32 dir) = 0;
    virtual tresult __stdcall getBusInfo(int32 type, int32 dir, int32 index, BusInfo& bus) = 0;
    virtual tresult __stdcall getRoutingInfo(void* inInfo, void* outInfo) = 0;
    virtual tresult __stdcall activateBus(int32 type, int32 dir, int32 index, TBool state) = 0;
    virtual tresult __stdcall setActive(TBool state) = 0;
    virtual tresult __stdcall setState(void* state) = 0;
    virtual tresult __stdcall getState(void* state) = 0;
};

struct ProcessSetup {
    int32 processMode;        // 0 = kRealtime
    int32 symbolicSampleSize; // 0 = kSample32
    int32 maxSamplesPerBlock;
    double sampleRate;
};

struct AudioBusBuffers {
    int32 numChannels;
    uint64_t silenceFlags;
    union {
        float** channelBuffers32;
        double** channelBuffers64;
    };
};

struct NoteOnEvent {
    int16_t channel;
    int16_t pitch;
    float tuning;
    float velocity;
    int32 length;
    int32 noteId;
};

struct NoteOffEvent {
    int16_t channel;
    int16_t pitch;
    float velocity;
    int32 noteId;
    float tuning;
};

struct VstEvent {
    int32 busIndex;
    int32 sampleOffset;
    double ppqPosition;
    uint16_t flags;
    uint16_t type; // 0 = NoteOn, 1 = NoteOff
    union {
        NoteOnEvent noteOn;
        NoteOffEvent noteOff;
        uint8_t raw[32];
    };
};

struct IEventList : public FUnknown {
    virtual int32   __stdcall getEventCount() = 0;
    virtual tresult __stdcall getEvent(int32 index, VstEvent& e) = 0;
    virtual tresult __stdcall addEvent(VstEvent& e) = 0;
};

struct ProcessData {
    int32 processMode;
    int32 symbolicSampleSize;
    int32 numSamples;
    int32 numInputs;
    int32 numOutputs;
    AudioBusBuffers* inputs;
    AudioBusBuffers* outputs;
    void* inputParameterChanges;
    void* outputParameterChanges;
    IEventList* inputEvents;
    IEventList* outputEvents;
    void* processContext;
};

struct IAudioProcessor : public FUnknown {
    virtual tresult __stdcall setBusArrangements(uint64_t* inputs, int32 numIns, uint64_t* outputs, int32 numOuts) = 0;
    virtual tresult __stdcall getBusArrangement(int32 dir, int32 index, uint64_t& arr) = 0;
    virtual tresult __stdcall canProcessSampleSize(int32 symbolicSampleSize) = 0;
    virtual uint32  __stdcall getLatencySamples() = 0;
    virtual tresult __stdcall setupProcessing(ProcessSetup& setup) = 0;
    virtual tresult __stdcall setProcessing(TBool state) = 0;
    virtual tresult __stdcall process(ProcessData& data) = 0;
    virtual uint32  __stdcall getTailSamples() = 0;
};

struct ViewRect {
    int32 left;
    int32 top;
    int32 right;
    int32 bottom;
};

struct IPlugView : public FUnknown {
    virtual tresult __stdcall isPlatformTypeSupported(FIDString type) = 0;
    virtual tresult __stdcall attached(void* parent, FIDString type) = 0;
    virtual tresult __stdcall removed() = 0;
    virtual tresult __stdcall onWheel(float distance) = 0;
    virtual tresult __stdcall onKeyDown(char16_t key, int16_t keyCode, int16_t modifiers) = 0;
    virtual tresult __stdcall onKeyUp(char16_t key, int16_t keyCode, int16_t modifiers) = 0;
    virtual tresult __stdcall getSize(ViewRect* size) = 0;
    virtual tresult __stdcall onSize(ViewRect* newSize) = 0;
    virtual tresult __stdcall onFocus(TBool state) = 0;
    virtual tresult __stdcall setFrame(void* frame) = 0;
    virtual tresult __stdcall canResize() = 0;
    virtual tresult __stdcall checkSizeConstraint(ViewRect* rect) = 0;
};

struct IEditController : public IPluginBase {
    virtual tresult __stdcall setComponentState(void* state) = 0;
    virtual tresult __stdcall setState(void* state) = 0;
    virtual tresult __stdcall getState(void* state) = 0;
    virtual int32   __stdcall getParameterCount() = 0;
    virtual tresult __stdcall getParameterInfo(int32 paramIndex, void* info) = 0;
    virtual tresult __stdcall getParamStringByValue(ParamID id, ParamValue valueNormalized, char16_t* string) = 0;
    virtual tresult __stdcall getParamValueByString(ParamID id, char16_t* string, ParamValue& valueNormalized) = 0;
    virtual ParamValue __stdcall normalizedParamToPlain(ParamID id, ParamValue valueNormalized) = 0;
    virtual ParamValue __stdcall plainParamToNormalized(ParamID id, ParamValue plainValue) = 0;
    virtual ParamValue __stdcall getParamNormalized(ParamID id) = 0;
    virtual tresult __stdcall setParamNormalized(ParamID id, ParamValue value) = 0;
    virtual tresult __stdcall setComponentHandler(void* handler) = 0;
    virtual IPlugView* __stdcall createView(FIDString name) = 0;
};

// Minimal Host Context implementing FUnknown
class SimpleHostContext final : public FUnknown {
public:
    tresult __stdcall queryInterface(const TUID, void** obj) override { *obj = nullptr; return kNoInterface; }
    uint32  __stdcall addRef() override { return 1; }
    uint32  __stdcall release() override { return 1; }
};

class SimpleEventList final : public IEventList {
public:
    tresult __stdcall queryInterface(const TUID, void** obj) override { *obj = nullptr; return kNoInterface; }
    uint32  __stdcall addRef() override { return 1; }
    uint32  __stdcall release() override { return 1; }
    int32   __stdcall getEventCount() override { return static_cast<int32>(events.size()); }
    tresult __stdcall getEvent(int32 index, VstEvent& e) override {
        if (index < 0 || index >= static_cast<int32>(events.size())) return kResultFalse;
        e = events[static_cast<size_t>(index)];
        return kResultOk;
    }
    tresult __stdcall addEvent(VstEvent& e) override { events.push_back(e); return kResultOk; }
    std::vector<VstEvent> events;
};

using GetFactoryProc = IPluginFactory* (__stdcall*)();
using InitDllProc = bool (__stdcall*)();
using ExitDllProc = bool (__stdcall*)();

LRESULT CALLBACK PluginEditorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace
#endif

namespace prgt::vst3 {

std::string resolveVst3BinaryPath(const std::string& vst3Path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(vst3Path);
    if (!fs::exists(p, ec)) return "";
    if (fs::is_regular_file(p, ec)) return p.string();
    // Standard VST3 bundle structure: Name.vst3/Contents/x86_64-win/Name.vst3
    const fs::path winDir = p / "Contents" / "x86_64-win";
    if (fs::exists(winDir, ec) && fs::is_directory(winDir, ec)) {
        for (const auto& entry : fs::directory_iterator(winDir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".vst3") {
                return entry.path().string();
            }
        }
    }
    return "";
}

struct Vst3PluginInstance::Impl {
#ifdef _WIN32
    HMODULE dll = nullptr;
    ExitDllProc exitDll = nullptr;
    IPluginFactory* factory = nullptr;
    IComponent* component = nullptr;
    IAudioProcessor* processor = nullptr;
    IEditController* controller = nullptr;
    bool controllerIsComponent = false;
    IPlugView* view = nullptr;
    HWND editorHwnd = nullptr;
    SimpleHostContext hostCtx;
    SimpleEventList pendingEvents;
    std::mutex eventMutex;
    std::vector<float> outL, outR, inL, inR;
#else
    std::mutex eventMutex;
#endif
};

Vst3PluginInstance::Vst3PluginInstance() : impl_(std::make_unique<Impl>()) {}

Vst3PluginInstance::~Vst3PluginInstance() {
    unload();
}

bool Vst3PluginInstance::load(const std::string& vst3Path, double sampleRate, int32_t maxBlockSize, std::string* errOut) {
    unload();
    const std::string binPath = resolveVst3BinaryPath(vst3Path);
    if (binPath.empty()) {
        if (errOut) *errOut = "VST3 binary not found at: " + vst3Path;
        return false;
    }

#ifdef _WIN32
    std::wstring wPath(binPath.begin(), binPath.end());
    impl_->dll = LoadLibraryW(wPath.c_str());
    if (!impl_->dll) {
        if (errOut) *errOut = "LoadLibraryW failed for VST3 binary";
        return false;
    }

    auto initDll = reinterpret_cast<InitDllProc>(GetProcAddress(impl_->dll, "InitDll"));
    impl_->exitDll = reinterpret_cast<ExitDllProc>(GetProcAddress(impl_->dll, "ExitDll"));
    auto getFactory = reinterpret_cast<GetFactoryProc>(GetProcAddress(impl_->dll, "GetPluginFactory"));
    if (initDll) initDll();

    if (!getFactory || !(impl_->factory = getFactory())) {
        if (errOut) *errOut = "GetPluginFactory missing or returned null";
        unload();
        return false;
    }

    const int32 count = impl_->factory->countClasses();
    PClassInfo chosen{};
    bool foundAudioClass = false;
    for (int32 i = 0; i < count; ++i) {
        PClassInfo ci{};
        if (impl_->factory->getClassInfo(i, &ci) == kResultOk) {
            if (std::strcmp(ci.category, "Audio Module Class") == 0) {
                chosen = ci;
                foundAudioClass = true;
                break;
            }
        }
    }
    if (!foundAudioClass) {
        if (errOut) *errOut = "No Audio Module Class found inside VST3 bundle";
        unload();
        return false;
    }

    pluginName_ = chosen.name[0] ? chosen.name : std::filesystem::path(vst3Path).stem().string();

    void* compObj = nullptr;
    if (impl_->factory->createInstance(chosen.cid, reinterpret_cast<FIDString>(kIID_IComponent), &compObj) != kResultOk || !compObj) {
        if (errOut) *errOut = "Failed to instantiate VST3 IComponent";
        unload();
        return false;
    }
    impl_->component = static_cast<IComponent*>(compObj);
    if (impl_->component->initialize(&impl_->hostCtx) != kResultOk) {
        if (errOut) *errOut = "VST3 IComponent::initialize() failed";
        unload();
        return false;
    }

    void* procObj = nullptr;
    if (impl_->component->queryInterface(reinterpret_cast<const char*>(kIID_IAudioProcessor), &procObj) != kResultOk || !procObj) {
        if (errOut) *errOut = "VST3 component does not expose IAudioProcessor";
        unload();
        return false;
    }
    impl_->processor = static_cast<IAudioProcessor*>(procObj);

    // Query or instantiate IEditController for native GUI hosting
    void* ctrlObj = nullptr;
    if (impl_->component->queryInterface(reinterpret_cast<const char*>(kIID_IEditController), &ctrlObj) == kResultOk && ctrlObj) {
        impl_->controller = static_cast<IEditController*>(ctrlObj);
        impl_->controllerIsComponent = true;
    } else {
        TUID ctrlCid{};
        if (impl_->component->getControllerClassId(ctrlCid) == kResultOk) {
            if (impl_->factory->createInstance(ctrlCid, reinterpret_cast<FIDString>(kIID_IEditController), &ctrlObj) == kResultOk && ctrlObj) {
                impl_->controller = static_cast<IEditController*>(ctrlObj);
                impl_->controller->initialize(&impl_->hostCtx);
                impl_->controllerIsComponent = false;
            }
        }
    }

    const int32 inAudioBuses = impl_->component->getBusCount(0, 0);
    const int32 inEventBuses = impl_->component->getBusCount(1, 0);
    isInstrument_ = (inEventBuses > 0 && inAudioBuses == 0);

    // Activate primary audio & event buses
    if (inAudioBuses > 0) impl_->component->activateBus(0, 0, 0, 1);
    if (impl_->component->getBusCount(0, 1) > 0) impl_->component->activateBus(0, 1, 0, 1);
    if (inEventBuses > 0) impl_->component->activateBus(1, 0, 0, 1);

    uint64_t stereo = 0x3ULL; // kSpeakerL | kSpeakerR
    impl_->processor->setBusArrangements(inAudioBuses > 0 ? &stereo : nullptr, inAudioBuses > 0 ? 1 : 0, &stereo, 1);

    prepare(sampleRate, maxBlockSize);
    loaded_ = true;
    return true;
#else
    (void)sampleRate;
    (void)maxBlockSize;
    if (errOut) *errOut = "Binary VST3 DLL loading requires Windows x64";
    return false;
#endif
}

void Vst3PluginInstance::unload() {
    closeEditorWindow();
#ifdef _WIN32
    if (impl_->processor) {
        impl_->processor->setProcessing(0);
        impl_->processor->release();
        impl_->processor = nullptr;
    }
    if (impl_->controller) {
        if (!impl_->controllerIsComponent) impl_->controller->terminate();
        impl_->controller->release();
        impl_->controller = nullptr;
    }
    if (impl_->component) {
        impl_->component->setActive(0);
        impl_->component->terminate();
        impl_->component->release();
        impl_->component = nullptr;
    }
    if (impl_->factory) {
        impl_->factory->release();
        impl_->factory = nullptr;
    }
    if (impl_->dll) {
        if (impl_->exitDll) impl_->exitDll();
        FreeLibrary(impl_->dll);
        impl_->dll = nullptr;
        impl_->exitDll = nullptr;
    }
#endif
    loaded_ = false;
}

void Vst3PluginInstance::prepare(double sampleRate, int32_t maxBlockSize) {
#ifdef _WIN32
    if (!impl_->component || !impl_->processor) return;
    impl_->processor->setProcessing(0);
    impl_->component->setActive(0);

    ProcessSetup setup{};
    setup.processMode = 0; // kRealtime
    setup.symbolicSampleSize = 0; // kSample32
    setup.maxSamplesPerBlock = maxBlockSize;
    setup.sampleRate = sampleRate;
    impl_->processor->setupProcessing(setup);
    impl_->component->setActive(1);
    impl_->processor->setProcessing(1);

    impl_->inL.assign(static_cast<size_t>(maxBlockSize), 0.0f);
    impl_->inR.assign(static_cast<size_t>(maxBlockSize), 0.0f);
    impl_->outL.assign(static_cast<size_t>(maxBlockSize), 0.0f);
    impl_->outR.assign(static_cast<size_t>(maxBlockSize), 0.0f);
#else
    (void)sampleRate;
    (void)maxBlockSize;
#endif
}

void Vst3PluginInstance::pushNoteOn(int32_t pitch, float velocity, int32_t sampleOffset) {
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(impl_->eventMutex);
    VstEvent ev{};
    ev.busIndex = 0;
    ev.sampleOffset = sampleOffset;
    ev.type = 0; // kNoteOnEvent
    ev.noteOn.channel = 0;
    ev.noteOn.pitch = static_cast<int16_t>(pitch);
    ev.noteOn.velocity = clampf(velocity, 0.0f, 1.0f);
    ev.noteOn.noteId = pitch;
    impl_->pendingEvents.events.push_back(ev);
#else
    (void)pitch; (void)velocity; (void)sampleOffset;
#endif
}

void Vst3PluginInstance::pushNoteOff(int32_t pitch, int32_t sampleOffset) {
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(impl_->eventMutex);
    VstEvent ev{};
    ev.busIndex = 0;
    ev.sampleOffset = sampleOffset;
    ev.type = 1; // kNoteOffEvent
    ev.noteOff.channel = 0;
    ev.noteOff.pitch = static_cast<int16_t>(pitch);
    ev.noteOff.velocity = 0.0f;
    ev.noteOff.noteId = pitch;
    impl_->pendingEvents.events.push_back(ev);
#else
    (void)pitch; (void)sampleOffset;
#endif
}

void Vst3PluginInstance::processStereo(AudioBuffer& buffer, double /*bpm*/, bool isEffectMode) {
#ifdef _WIN32
    if (!loaded_ || !impl_->processor) return;
    const size_t n = buffer.frames();
    if (impl_->outL.size() < n) {
        impl_->inL.resize(n); impl_->inR.resize(n);
        impl_->outL.resize(n); impl_->outR.resize(n);
    }

    if (isEffectMode) {
        std::memcpy(impl_->inL.data(), buffer.left.data(), n * sizeof(float));
        std::memcpy(impl_->inR.data(), buffer.right.data(), n * sizeof(float));
    } else {
        std::fill(impl_->inL.begin(), impl_->inL.begin() + static_cast<std::ptrdiff_t>(n), 0.0f);
        std::fill(impl_->inR.begin(), impl_->inR.begin() + static_cast<std::ptrdiff_t>(n), 0.0f);
    }
    std::fill(impl_->outL.begin(), impl_->outL.begin() + static_cast<std::ptrdiff_t>(n), 0.0f);
    std::fill(impl_->outR.begin(), impl_->outR.begin() + static_cast<std::ptrdiff_t>(n), 0.0f);

    float* inPtrs[2] = {impl_->inL.data(), impl_->inR.data()};
    float* outPtrs[2] = {impl_->outL.data(), impl_->outR.data()};

    AudioBusBuffers inBus{};
    inBus.numChannels = 2;
    inBus.channelBuffers32 = inPtrs;

    AudioBusBuffers outBus{};
    outBus.numChannels = 2;
    outBus.channelBuffers32 = outPtrs;

    SimpleEventList blockEvents;
    {
        std::lock_guard<std::mutex> lock(impl_->eventMutex);
        blockEvents.events.swap(impl_->pendingEvents.events);
    }

    ProcessData data{};
    data.processMode = 0;
    data.symbolicSampleSize = 0;
    data.numSamples = static_cast<int32>(n);
    data.numInputs = isEffectMode ? 1 : 0;
    data.numOutputs = 1;
    data.inputs = isEffectMode ? &inBus : nullptr;
    data.outputs = &outBus;
    data.inputEvents = &blockEvents;

    if (impl_->processor->process(data) == kResultOk) {
        if (isEffectMode) {
            std::memcpy(buffer.left.data(), impl_->outL.data(), n * sizeof(float));
            std::memcpy(buffer.right.data(), impl_->outR.data(), n * sizeof(float));
        } else {
            for (size_t i = 0; i < n; ++i) {
                buffer.left[i] += impl_->outL[i];
                buffer.right[i] += impl_->outR[i];
            }
        }
    }
#else
    (void)buffer; (void)isEffectMode;
#endif
}

bool Vst3PluginInstance::openEditorWindow(void* parentHwnd) {
#ifdef _WIN32
    if (!loaded_ || !impl_->controller) return false;
    if (impl_->editorHwnd) {
        ShowWindow(impl_->editorHwnd, SW_SHOW);
        SetForegroundWindow(impl_->editorHwnd);
        return true;
    }

    impl_->view = impl_->controller->createView("editor");
    if (!impl_->view) return false;
    if (impl_->view->isPlatformTypeSupported("HWND") != kResultOk) {
        impl_->view->release();
        impl_->view = nullptr;
        return false;
    }

    ViewRect rc{0, 0, 800, 520};
    impl_->view->getSize(&rc);
    const int w = (std::max)(240, static_cast<int>(rc.right - rc.left));
    const int h = (std::max)(180, static_cast<int>(rc.bottom - rc.top));

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW wc{sizeof(wc), CS_HREDRAW | CS_VREDRAW, PluginEditorWndProc, 0, 0,
                       GetModuleHandleW(nullptr), nullptr, LoadCursor(nullptr, IDC_ARROW),
                       reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1), nullptr, L"PrGtVst3EditorClass", nullptr};
        RegisterClassExW(&wc);
        classRegistered = true;
    }

    std::wstring title(pluginName_.begin(), pluginName_.end());
    title = L"PrGt VST3 Host — " + title;
    RECT winRc{0, 0, w, h};
    AdjustWindowRect(&winRc, WS_OVERLAPPEDWINDOW, FALSE);

    impl_->editorHwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW, L"PrGtVst3EditorClass", title.c_str(),
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        winRc.right - winRc.left, winRc.bottom - winRc.top,
        static_cast<HWND>(parentHwnd), nullptr, GetModuleHandleW(nullptr), nullptr);

    if (!impl_->editorHwnd) {
        impl_->view->release();
        impl_->view = nullptr;
        return false;
    }

    if (impl_->view->attached(impl_->editorHwnd, "HWND") != kResultOk) {
        DestroyWindow(impl_->editorHwnd);
        impl_->editorHwnd = nullptr;
        impl_->view->release();
        impl_->view = nullptr;
        return false;
    }

    ShowWindow(impl_->editorHwnd, SW_SHOW);
    UpdateWindow(impl_->editorHwnd);
    return true;
#else
    (void)parentHwnd;
    return false;
#endif
}

void Vst3PluginInstance::closeEditorWindow() {
#ifdef _WIN32
    if (impl_->view) {
        impl_->view->removed();
        impl_->view->release();
        impl_->view = nullptr;
    }
    if (impl_->editorHwnd) {
        DestroyWindow(impl_->editorHwnd);
        impl_->editorHwnd = nullptr;
    }
#endif
}


bool Vst3PluginInstance::savePresetFile(const std::string& presetPath) const {
    if (!loaded_) return false;
#ifdef _WIN32
    if (!impl_->component) return false;
    MemoryBStream compStream;
    impl_->component->getState(&compStream);
    MemoryBStream ctrlStream;
    if (impl_->controller && !impl_->controllerIsComponent) {
        impl_->controller->getState(&ctrlStream);
    }

    std::ofstream out(presetPath, std::ios::binary);
    if (!out) return false;
    const uint32_t compSz = static_cast<uint32_t>(compStream.data.size());
    const uint32_t ctrlSz = static_cast<uint32_t>(ctrlStream.data.size());
    out.write("PRGTVST3", 8);
    out.write(reinterpret_cast<const char*>(&compSz), 4);
    out.write(reinterpret_cast<const char*>(&ctrlSz), 4);
    if (compSz > 0) out.write(reinterpret_cast<const char*>(compStream.data.data()), static_cast<std::streamsize>(compSz));
    if (ctrlSz > 0) out.write(reinterpret_cast<const char*>(ctrlStream.data.data()), static_cast<std::streamsize>(ctrlSz));
    return out.good();
#else
    (void)presetPath;
    return false;
#endif
}

bool Vst3PluginInstance::loadPresetFile(const std::string& presetPath) {
    if (!loaded_) return false;
#ifdef _WIN32
    if (!impl_->component) return false;
    std::ifstream in(presetPath, std::ios::binary);
    if (!in) return false;
    char magic[8];
    in.read(magic, 8);
    if (!in || std::string(magic, 8) != "PRGTVST3") return false;
    uint32_t compSz = 0, ctrlSz = 0;
    in.read(reinterpret_cast<char*>(&compSz), 4);
    in.read(reinterpret_cast<char*>(&ctrlSz), 4);

    MemoryBStream compStream;
    if (compSz > 0) {
        compStream.data.resize(compSz);
        in.read(reinterpret_cast<char*>(compStream.data.data()), static_cast<std::streamsize>(compSz));
        impl_->component->setState(&compStream);
        if (impl_->controller) {
            int64 dummy = 0;
            compStream.seek(0, 0, &dummy);
            impl_->controller->setComponentState(&compStream);
        }
    }
    if (ctrlSz > 0 && impl_->controller && !impl_->controllerIsComponent) {
        MemoryBStream ctrlStream;
        ctrlStream.data.resize(ctrlSz);
        in.read(reinterpret_cast<char*>(ctrlStream.data.data()), static_cast<std::streamsize>(ctrlSz));
        impl_->controller->setState(&ctrlStream);
    }
    return true;
#else
    (void)presetPath;
    return false;
#endif
}

Vst3InstrumentAdapter::Vst3InstrumentAdapter(std::unique_ptr<Vst3PluginInstance> instance)
    : instance_(std::move(instance)) {
    activePreset_ = instance_ ? instance_->pluginName() : "VST3";
}

Vst3InstrumentAdapter::~Vst3InstrumentAdapter() {
    closeNativeEditor();
}

void Vst3InstrumentAdapter::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    if (instance_) instance_->prepare(sampleRate, 2048);
}

void Vst3InstrumentAdapter::noteOn(int note, float velocity, float, float, bool) {
    if (instance_) instance_->pushNoteOn(note, velocity, 0);
}

void Vst3InstrumentAdapter::noteOff(int note) {
    if (instance_) instance_->pushNoteOff(note, 0);
}

void Vst3InstrumentAdapter::allNotesOff() {
    if (!instance_) return;
    for (int n = 0; n < 128; ++n) instance_->pushNoteOff(n, 0);
}

void Vst3InstrumentAdapter::render(AudioBuffer& outBuffer) {
    if (instance_) instance_->processStereo(outBuffer, 128.0, false);
}

Vst3EffectAdapter::Vst3EffectAdapter(std::unique_ptr<Vst3PluginInstance> instance)
    : instance_(std::move(instance)) {}

Vst3EffectAdapter::~Vst3EffectAdapter() {
    closeNativeEditor();
}

void Vst3EffectAdapter::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    if (instance_) instance_->prepare(sampleRate, 2048);
}

void Vst3EffectAdapter::process(AudioBuffer& buffer, double bpm) {
    if (bypassed || !instance_) return;
    AudioBuffer wet = buffer;
    instance_->processStereo(wet, bpm, true);
    for (size_t i = 0; i < buffer.frames(); ++i) {
        buffer.left[i] = buffer.left[i] + (wet.left[i] - buffer.left[i]) * mix;
        buffer.right[i] = buffer.right[i] + (wet.right[i] - buffer.right[i]) * mix;
    }
}

} // namespace prgt::vst3
