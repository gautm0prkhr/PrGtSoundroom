// File: modules/host/include/prgt/host/vst3_host.hpp
// Purpose: v0.3 Windows VST3 scanner & full COM host (Audio, MIDI, IEditController, State, IPlugView HWND GUI)
#pragma once

#include "prgt/engine/lock_free_queue.hpp"
#include "prgt/host/native_plugin.hpp"
#include "prgt/host/vst3_abi_minimal.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace prgt::host {

struct Vst3PluginDescriptor {
    std::filesystem::path binaryPath;
    std::string           pluginName;
    std::string           vendor;
    std::string           category;
};

class Vst3Scanner {
public:
    static std::vector<std::filesystem::path> defaultSearchPaths();
    static std::vector<Vst3PluginDescriptor> scanDirectories(const std::vector<std::filesystem::path>& roots);
};

class Vst3PluginInstance final : public INativePlugin {
public:
    Vst3PluginInstance() = default;
    ~Vst3PluginInstance() override;

    Vst3PluginInstance(const Vst3PluginInstance&) = delete;
    Vst3PluginInstance& operator=(const Vst3PluginInstance&) = delete;

    bool load(const std::filesystem::path& vst3BinaryPath, std::string& outError);
    void unload();

    [[nodiscard]] bool isLoaded() const noexcept { return processor_ != nullptr; }
    [[nodiscard]] const std::filesystem::path& loadedPath() const noexcept { return loadedPath_; }

    [[nodiscard]] std::string pluginId() const override { return id_; }
    [[nodiscard]] std::string displayName() const override { return name_; }
    [[nodiscard]] bool isInstrument() const noexcept override { return isInstrument_; }

    void prepare(double sampleRate, uint32_t maxBlockSize) override;
    void reset() noexcept override;
    void process(engine::StereoBuffer& outBuffer,
                 const engine::MidiBlock& midi,
                 uint32_t numFrames) noexcept override;

    // v0.3: Full IEditController parameter exposure & lock-free audio thread automation queue
    [[nodiscard]] uint32_t parameterCount() const noexcept override;
    [[nodiscard]] std::string parameterName(uint32_t index) const override;
    [[nodiscard]] float getParameter(uint32_t index) const noexcept override;
    void setParameter(uint32_t index, float normalizedValue) noexcept override;

    // v0.3: Native Win32 IPlugView editor window lifecycle
    [[nodiscard]] bool hasEditorWindow() const noexcept override { return controller_ != nullptr; }
    bool openEditorWindow(void* parentHwnd) override;
    void closeEditorWindow() override;

    // v0.3: Binary component/controller state serialization
    bool savePresetState(std::vector<uint8_t>& outBytes) override;
    bool loadPresetState(const std::vector<uint8_t>& bytes) override;

private:
    struct ParamUpdate {
        vst3::ParamID id = 0;
        double        value = 0.0;
    };

    struct CachedParam {
        vst3::ParamID id = 0;
        std::string   name;
        float         value = 0.0f;
    };

    class SingleParamQueue final : public vst3::IParamValueQueue {
    public:
        void reset(vst3::ParamID id, double value) noexcept { id_ = id; value_ = value; }
        vst3::TResult PRGT_VST3_CALL queryInterface(const vst3::TUID, void**) override { return vst3::kNoInterface; }
        vst3::uint32  PRGT_VST3_CALL addRef() override { return 1; }
        vst3::uint32  PRGT_VST3_CALL release() override { return 1; }
        vst3::ParamID PRGT_VST3_CALL getParameterId() override { return id_; }
        vst3::int32   PRGT_VST3_CALL getPointCount() override { return 1; }
        vst3::TResult PRGT_VST3_CALL getPoint(vst3::int32 index, vst3::int32& sampleOffset, vst3::ParamValue& val) override {
            if (index != 0) return vst3::kResultFalse;
            sampleOffset = 0;
            val = value_;
            return vst3::kResultOk;
        }
        vst3::TResult PRGT_VST3_CALL addPoint(vst3::int32, vst3::ParamValue, vst3::int32&) override {
            return vst3::kResultFalse;
        }
    private:
        vst3::ParamID id_ = 0;
        double value_ = 0.0;
    };

    class BlockParamChanges final : public vst3::IParameterChanges {
    public:
        static constexpr std::size_t kMaxPerBlock = 64;
        void clear() noexcept { count_ = 0; }
        void push(vst3::ParamID id, double value) noexcept {
            for (std::size_t i = 0; i < count_; ++i) {
                if (queues_[i].getParameterId() == id) {
                    queues_[i].reset(id, value);
                    return;
                }
            }
            if (count_ < kMaxPerBlock) {
                queues_[count_++].reset(id, value);
            }
        }
        vst3::TResult PRGT_VST3_CALL queryInterface(const vst3::TUID, void**) override { return vst3::kNoInterface; }
        vst3::uint32  PRGT_VST3_CALL addRef() override { return 1; }
        vst3::uint32  PRGT_VST3_CALL release() override { return 1; }
        vst3::int32   PRGT_VST3_CALL getParameterCount() override { return static_cast<vst3::int32>(count_); }
        vst3::IParamValueQueue* PRGT_VST3_CALL getParameterData(vst3::int32 index) override {
            if (index < 0 || static_cast<std::size_t>(index) >= count_) return nullptr;
            return &queues_[static_cast<std::size_t>(index)];
        }
        vst3::IParamValueQueue* PRGT_VST3_CALL addParameterData(const vst3::ParamID& id, vst3::int32& index) override {
            if (count_ >= kMaxPerBlock) return nullptr;
            index = static_cast<vst3::int32>(count_);
            queues_[count_].reset(id, 0.0);
            return &queues_[count_++];
        }
    private:
        std::array<SingleParamQueue, kMaxPerBlock> queues_{};
        std::size_t count_ = 0;
    };

    class BlockEventList final : public vst3::IEventList {
    public:
        void clear() noexcept { count_ = 0; }
        vst3::TResult PRGT_VST3_CALL queryInterface(const vst3::TUID, void**) override { return vst3::kNoInterface; }
        vst3::uint32  PRGT_VST3_CALL addRef() override { return 1; }
        vst3::uint32  PRGT_VST3_CALL release() override { return 1; }
        vst3::int32   PRGT_VST3_CALL getEventCount() override { return static_cast<vst3::int32>(count_); }
        vst3::TResult PRGT_VST3_CALL getEvent(vst3::int32 index, vst3::Event& e) override {
            if (index < 0 || static_cast<uint32_t>(index) >= count_) return vst3::kResultFalse;
            e = events_[index];
            return vst3::kResultOk;
        }
        vst3::TResult PRGT_VST3_CALL addEvent(vst3::Event& e) override {
            if (count_ >= events_.size()) return vst3::kResultFalse;
            events_[count_++] = e;
            return vst3::kResultOk;
        }
    private:
        std::array<vst3::Event, engine::MidiBlock::kMaxEvents> events_{};
        uint32_t count_ = 0;
    };

    class HostContext final : public vst3::FUnknown {
    public:
        vst3::TResult PRGT_VST3_CALL queryInterface(const vst3::TUID, void**) override { return vst3::kNoInterface; }
        vst3::uint32  PRGT_VST3_CALL addRef() override { return 1; }
        vst3::uint32  PRGT_VST3_CALL release() override { return 1; }
    };

    class EditorPlugFrame final : public vst3::IPlugFrame {
    public:
        void setHwnd(void* hwnd) noexcept { hwnd_ = hwnd; }
        vst3::TResult PRGT_VST3_CALL queryInterface(const vst3::TUID iid, void** obj) override {
            if (std::memcmp(iid, vst3::kIPlugFrameIID, 16) == 0) {
                *obj = static_cast<vst3::IPlugFrame*>(this);
                return vst3::kResultOk;
            }
            *obj = nullptr;
            return vst3::kNoInterface;
        }
        vst3::uint32  PRGT_VST3_CALL addRef() override { return 1; }
        vst3::uint32  PRGT_VST3_CALL release() override { return 1; }
        vst3::TResult PRGT_VST3_CALL resizeView(vst3::IPlugView* view, vst3::ViewRect* newSize) override;
    private:
        void* hwnd_ = nullptr;
    };

    void*                   moduleHandle_ = nullptr;
    vst3::IPluginFactory*   factory_      = nullptr;
    vst3::IComponent*       component_    = nullptr;
    vst3::IAudioProcessor*  processor_    = nullptr;
    vst3::IEditController*  controller_   = nullptr;
    bool                    controllerIsSeparate_ = false;

    vst3::IPlugView*        plugView_     = nullptr;
    void*                   editorHwnd_   = nullptr;
    EditorPlugFrame         plugFrame_{};

    HostContext             hostContext_{};
    BlockEventList          eventList_{};
    BlockParamChanges       paramChanges_{};
    engine::SpscRingBuffer<ParamUpdate, 256> pendingParams_{};
    std::vector<CachedParam> cachedParams_;
    engine::StereoBuffer    scratchInput_{};

    std::filesystem::path   loadedPath_;
    std::string             id_;
    std::string             name_;
    bool                    isInstrument_ = true;
    bool                    processingActive_ = false;
};

} // namespace prgt::host
