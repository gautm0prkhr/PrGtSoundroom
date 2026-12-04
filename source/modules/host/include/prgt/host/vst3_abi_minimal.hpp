// File: modules/host/include/prgt/host/vst3_abi_minimal.hpp
// Purpose: Clean-room Windows COM/VST3 ABI declarations covering Audio, MIDI, IEditController,
//          IParameterChanges, IBStream state serialization, and Win32 IPlugView editor windows
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace prgt::host::vst3 {

using TResult    = int32_t;
using TUID       = char[16];
using uint32     = uint32_t;
using int32      = int32_t;
using int64      = int64_t;
using ParamID    = uint32_t;
using ParamValue = double;

static constexpr TResult kResultOk    = 0;
static constexpr TResult kResultTrue  = 0;
static constexpr TResult kResultFalse = 1;
static constexpr TResult kNoInterface = static_cast<int32_t>(0x80004002L);

// Standard VST3 COM IIDs (Windows little-endian byte order)
static constexpr TUID kIPluginFactoryIID = {
    (char)0x41,(char)0x26,(char)0xA4,(char)0x7A,(char)0xF8,(char)0x0A,(char)0x42,(char)0xC2,
    (char)0xA4,(char)0x62,(char)0x92,(char)0xD8,(char)0x6B,(char)0xD0,(char)0x7E,(char)0x76
};
static constexpr TUID kIComponentIID = {
    (char)0x64,(char)0x51,(char)0x31,(char)0xE8,(char)0x5C,(char)0x61,(char)0x48,(char)0x84,
    (char)0x90,(char)0x47,(char)0x93,(char)0x40,(char)0xA3,(char)0x6D,(char)0x38,(char)0xC1
};
static constexpr TUID kIAudioProcessorIID = {
    (char)0x92,(char)0x9D,(char)0x04,(char)0x42,(char)0x8F,(char)0x93,(char)0x4B,(char)0x85,
    (char)0xB0,(char)0xF4,(char)0x58,(char)0x76,(char)0x9A,(char)0xE2,(char)0xE9,(char)0x85
};
static constexpr TUID kIEditControllerIID = {
    (char)0xB7,(char)0x5D,(char)0xD7,(char)0xDC,(char)0xDC,(char)0xC5,(char)0x4B,(char)0x89,
    (char)0x9E,(char)0x11,(char)0x02,(char)0xD8,(char)0x17,(char)0xDC,(char)0x8F,(char)0x86
};
static constexpr TUID kIBStreamIID = {
    (char)0x64,(char)0x72,(char)0x6B,(char)0xC3,(char)0x6E,(char)0x25,(char)0x45,(char)0x46,
    (char)0x92,(char)0x8C,(char)0x6F,(char)0x74,(char)0x58,(char)0x26,(char)0x6F,(char)0x31
};
static constexpr TUID kIPlugFrameIID = {
    (char)0x26,(char)0x57,(char)0x7E,(char)0x36,(char)0xB5,(char)0x92,(char)0x4C,(char)0x5F,
    (char)0x84,(char)0x49,(char)0x4B,(char)0xE9,(char)0x96,(char)0x57,(char)0xE0,(char)0x0E
};

#ifdef _WIN32
#define PRGT_VST3_CALL __stdcall
#else
#define PRGT_VST3_CALL
#endif

struct FUnknown {
    virtual TResult PRGT_VST3_CALL queryInterface(const TUID iid, void** obj) = 0;
    virtual uint32  PRGT_VST3_CALL addRef() = 0;
    virtual uint32  PRGT_VST3_CALL release() = 0;
};

struct IBStream : public FUnknown {
    enum IStreamSeekMode : int32 { kIBSeekSet = 0, kIBSeekCur = 1, kIBSeekEnd = 2 };
    virtual TResult PRGT_VST3_CALL read(void* buffer, int32 numBytes, int32* numBytesRead = nullptr) = 0;
    virtual TResult PRGT_VST3_CALL write(void* buffer, int32 numBytes, int32* numBytesWritten = nullptr) = 0;
    virtual TResult PRGT_VST3_CALL seek(int64 pos, int32 mode, int64* result = nullptr) = 0;
    virtual TResult PRGT_VST3_CALL tell(int64* pos) = 0;
};

class MemoryBStream final : public IBStream {
public:
    explicit MemoryBStream(std::vector<uint8_t> initial = {}) : data_(std::move(initial)) {}

    TResult PRGT_VST3_CALL queryInterface(const TUID iid, void** obj) override {
        if (std::memcmp(iid, kIBStreamIID, 16) == 0) {
            *obj = static_cast<IBStream*>(this);
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PRGT_VST3_CALL addRef() override { return 1; }
    uint32 PRGT_VST3_CALL release() override { return 1; }

    TResult PRGT_VST3_CALL read(void* buffer, int32 numBytes, int32* numBytesRead) override {
        if (numBytes < 0 || !buffer) return kResultFalse;
        const int64 avail = static_cast<int64>(data_.size()) - pos_;
        const int32 toRead = static_cast<int32>(std::clamp<int64>(numBytes, 0, std::max<int64>(0, avail)));
        if (toRead > 0) {
            std::memcpy(buffer, data_.data() + pos_, static_cast<std::size_t>(toRead));
            pos_ += toRead;
        }
        if (numBytesRead) *numBytesRead = toRead;
        return kResultOk;
    }

    TResult PRGT_VST3_CALL write(void* buffer, int32 numBytes, int32* numBytesWritten) override {
        if (numBytes < 0 || !buffer) return kResultFalse;
        const std::size_t endPos = static_cast<std::size_t>(pos_) + static_cast<std::size_t>(numBytes);
        if (endPos > data_.size()) data_.resize(endPos);
        if (numBytes > 0) {
            std::memcpy(data_.data() + pos_, buffer, static_cast<std::size_t>(numBytes));
            pos_ += numBytes;
        }
        if (numBytesWritten) *numBytesWritten = numBytes;
        return kResultOk;
    }

    TResult PRGT_VST3_CALL seek(int64 pos, int32 mode, int64* result) override {
        int64 next = pos_;
        if (mode == kIBSeekSet)      next = pos;
        else if (mode == kIBSeekCur) next = pos_ + pos;
        else if (mode == kIBSeekEnd) next = static_cast<int64>(data_.size()) + pos;
        pos_ = std::clamp<int64>(next, 0, static_cast<int64>(data_.size()));
        if (result) *result = pos_;
        return kResultOk;
    }

    TResult PRGT_VST3_CALL tell(int64* pos) override {
        if (pos) *pos = pos_;
        return kResultOk;
    }

    void rewind() noexcept { pos_ = 0; }
    [[nodiscard]] const std::vector<uint8_t>& bytes() const noexcept { return data_; }

private:
    std::vector<uint8_t> data_;
    int64 pos_ = 0;
};

struct PFactoryInfo {
    char  vendor[64];
    char  url[256];
    char  email[128];
    int32 flags;
};

struct PClassInfo {
    TUID  cid;
    int32 cardinality;
    char  category[32];
    char  name[64];
};

struct IPluginFactory : public FUnknown {
    virtual TResult PRGT_VST3_CALL getFactoryInfo(PFactoryInfo* info) = 0;
    virtual int32   PRGT_VST3_CALL countClasses() = 0;
    virtual TResult PRGT_VST3_CALL getClassInfo(int32 index, PClassInfo* info) = 0;
    virtual TResult PRGT_VST3_CALL createInstance(const char* cid, const char* iid, void** obj) = 0;
};

struct IPluginBase : public FUnknown {
    virtual TResult PRGT_VST3_CALL initialize(FUnknown* context) = 0;
    virtual TResult PRGT_VST3_CALL terminate() = 0;
};

struct RoutingInfo {
    int32 mediaType;
    int32 busIndex;
    int32 channel;
};

struct BusInfo {
    int32    mediaType;
    int32    direction;
    int32    channelCount;
    char16_t name[128];
    int32    busType;
    uint32   flags;
};

struct IComponent : public IPluginBase {
    virtual TResult PRGT_VST3_CALL getControllerClassId(TUID classId) = 0;
    virtual TResult PRGT_VST3_CALL setIoMode(int32 mode) = 0;
    virtual int32   PRGT_VST3_CALL getBusCount(int32 type, int32 dir) = 0;
    virtual TResult PRGT_VST3_CALL getBusInfo(int32 type, int32 dir, int32 index, BusInfo& bus) = 0;
    virtual TResult PRGT_VST3_CALL getRoutingInfo(RoutingInfo& inInfo, RoutingInfo& outInfo) = 0;
    virtual TResult PRGT_VST3_CALL activateBus(int32 type, int32 dir, int32 index, uint8_t state) = 0;
    virtual TResult PRGT_VST3_CALL setActive(uint8_t state) = 0;
    virtual TResult PRGT_VST3_CALL setState(IBStream* state) = 0;
    virtual TResult PRGT_VST3_CALL getState(IBStream* state) = 0;
};

struct ViewRect {
    int32 left   = 0;
    int32 top    = 0;
    int32 right  = 640;
    int32 bottom = 420;
    [[nodiscard]] int32 width() const noexcept  { return right - left; }
    [[nodiscard]] int32 height() const noexcept { return bottom - top; }
};

struct IPlugView;

struct IPlugFrame : public FUnknown {
    virtual TResult PRGT_VST3_CALL resizeView(IPlugView* view, ViewRect* newSize) = 0;
};

struct IPlugView : public FUnknown {
    virtual TResult PRGT_VST3_CALL isPlatformTypeSupported(const char* type) = 0;
    virtual TResult PRGT_VST3_CALL attached(void* parent, const char* type) = 0;
    virtual TResult PRGT_VST3_CALL removed() = 0;
    virtual TResult PRGT_VST3_CALL onWheel(float distance) = 0;
    virtual TResult PRGT_VST3_CALL onKeyDown(char16_t key, int16_t keyCode, int16_t modifiers) = 0;
    virtual TResult PRGT_VST3_CALL onKeyUp(char16_t key, int16_t keyCode, int16_t modifiers) = 0;
    virtual TResult PRGT_VST3_CALL getSize(ViewRect* size) = 0;
    virtual TResult PRGT_VST3_CALL onSize(ViewRect* newSize) = 0;
    virtual TResult PRGT_VST3_CALL onFocus(uint8_t state) = 0;
    virtual TResult PRGT_VST3_CALL setFrame(IPlugFrame* frame) = 0;
    virtual TResult PRGT_VST3_CALL canResize() = 0;
    virtual TResult PRGT_VST3_CALL checkSizeConstraint(ViewRect* rect) = 0;
};

struct ParameterInfo {
    ParamID  id;
    char16_t title[128];
    char16_t shortTitle[128];
    char16_t units[128];
    int32    stepCount;
    ParamValue defaultNormalizedValue;
    int32    unitId;
    int32    flags;
};

struct IEditController : public IPluginBase {
    virtual TResult    PRGT_VST3_CALL setComponentState(IBStream* state) = 0;
    virtual TResult    PRGT_VST3_CALL setState(IBStream* state) = 0;
    virtual TResult    PRGT_VST3_CALL getState(IBStream* state) = 0;
    virtual int32      PRGT_VST3_CALL getParameterCount() = 0;
    virtual TResult    PRGT_VST3_CALL getParameterInfo(int32 paramIndex, ParameterInfo& info) = 0;
    virtual TResult    PRGT_VST3_CALL getParamStringByValue(ParamID id, ParamValue valueNormalized, char16_t* string) = 0;
    virtual TResult    PRGT_VST3_CALL getParamValueByString(ParamID id, char16_t* string, ParamValue& valueNormalized) = 0;
    virtual ParamValue PRGT_VST3_CALL normalizedParamToPlain(ParamID id, ParamValue valueNormalized) = 0;
    virtual ParamValue PRGT_VST3_CALL plainParamToNormalized(ParamID id, ParamValue plainValue) = 0;
    virtual ParamValue PRGT_VST3_CALL getParamNormalized(ParamID id) = 0;
    virtual TResult    PRGT_VST3_CALL setParamNormalized(ParamID id, ParamValue value) = 0;
    virtual TResult    PRGT_VST3_CALL setComponentHandler(FUnknown* handler) = 0;
    virtual IPlugView* PRGT_VST3_CALL createView(const char* name) = 0;
};

struct IParamValueQueue : public FUnknown {
    virtual ParamID PRGT_VST3_CALL getParameterId() = 0;
    virtual int32   PRGT_VST3_CALL getPointCount() = 0;
    virtual TResult PRGT_VST3_CALL getPoint(int32 index, int32& sampleOffset, ParamValue& value) = 0;
    virtual TResult PRGT_VST3_CALL addPoint(int32 sampleOffset, ParamValue value, int32& index) = 0;
};

struct IParameterChanges : public FUnknown {
    virtual int32             PRGT_VST3_CALL getParameterCount() = 0;
    virtual IParamValueQueue* PRGT_VST3_CALL getParameterData(int32 index) = 0;
    virtual IParamValueQueue* PRGT_VST3_CALL addParameterData(const ParamID& id, int32& index) = 0;
};

struct ProcessSetup {
    int32  processMode;
    int32  symbolicSampleSize;
    int32  maxSamplesPerBlock;
    double sampleRate;
};

struct AudioBusBuffers {
    int32  numChannels;
    uint64_t silenceFlags;
    union {
        float**  channelBuffers32;
        double** channelBuffers64;
    };
};

struct NoteOnEvent {
    int16_t channel;
    int16_t pitch;
    float   tuning;
    float   velocity;
    int32_t length;
    int32_t noteId;
};

struct NoteOffEvent {
    int16_t channel;
    int16_t pitch;
    float   velocity;
    int32_t noteId;
    float   tuning;
};

struct Event {
    int32_t  busIndex;
    int32_t  sampleOffset;
    double   ppqPosition;
    uint16_t flags;
    uint16_t type;
    union {
        NoteOnEvent  noteOn;
        NoteOffEvent noteOff;
    };
};

struct IEventList : public FUnknown {
    virtual int32   PRGT_VST3_CALL getEventCount() = 0;
    virtual TResult PRGT_VST3_CALL getEvent(int32 index, Event& e) = 0;
    virtual TResult PRGT_VST3_CALL addEvent(Event& e) = 0;
};

struct ProcessData {
    int32              processMode;
    int32              symbolicSampleSize;
    int32              numSamples;
    int32              numInputs;
    int32              numOutputs;
    AudioBusBuffers*   inputs;
    AudioBusBuffers*   outputs;
    IParameterChanges* inputParameterChanges;
    IParameterChanges* outputParameterChanges;
    IEventList*        inputEvents;
    IEventList*        outputEvents;
    void*              processContext;
};

struct IAudioProcessor : public FUnknown {
    virtual TResult PRGT_VST3_CALL setBusArrangements(uint64_t* inputs, int32 numIns,
                                                      uint64_t* outputs, int32 numOuts) = 0;
    virtual TResult PRGT_VST3_CALL getBusArrangement(int32 dir, int32 index, uint64_t& arr) = 0;
    virtual TResult PRGT_VST3_CALL canProcessSampleSize(int32 symbolicSampleSize) = 0;
    virtual uint32  PRGT_VST3_CALL getLatencySamples() = 0;
    virtual TResult PRGT_VST3_CALL setupProcessing(ProcessSetup& setup) = 0;
    virtual TResult PRGT_VST3_CALL setProcessing(uint8_t state) = 0;
    virtual TResult PRGT_VST3_CALL process(ProcessData& data) = 0;
    virtual uint32  PRGT_VST3_CALL getTailSamples() = 0;
};

using GetFactoryProc = IPluginFactory* (PRGT_VST3_CALL*)();
using InitDllProc    = bool (PRGT_VST3_CALL*)();
using ExitDllProc    = bool (PRGT_VST3_CALL*)();

} // namespace prgt::host::vst3
