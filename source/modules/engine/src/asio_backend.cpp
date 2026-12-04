// File: modules/engine/src/asio_backend.cpp
// Purpose: Windows Registry ASIO driver enumeration and COM IASIO vtable binding
#include "prgt/engine/asio_backend.hpp"

#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace prgt::engine {

namespace {

using AsioBool       = long;
using AsioError      = long;
using AsioSampleType = long;

static constexpr AsioError kAsioOk = 0;

static constexpr AsioSampleType kAsioSTInt16LSB   = 16;
static constexpr AsioSampleType kAsioSTInt24LSB   = 17;
static constexpr AsioSampleType kAsioSTInt32LSB   = 18;
static constexpr AsioSampleType kAsioSTFloat32LSB = 19;

struct AsioClockSource {
    long index;
    long associatedChannel;
    long associatedGroup;
    AsioBool isCurrentSource;
    char name[32];
};

struct AsioChannelInfo {
    long channel;
    AsioBool isInput;
    AsioBool isActive;
    long channelGroup;
    AsioSampleType type;
    char name[32];
};

struct AsioBufferInfo {
    AsioBool isInput;
    long channelNum;
    void* buffers[2];
};

struct AsioCallbacks {
    void (*bufferSwitch)(long doubleBufferIndex, AsioBool directProcess);
    void (*sampleRateDidChange)(double sRate);
    long (*asioMessage)(long selector, long value, void* message, double* opt);
    void* (*bufferSwitchTimeInfo)(void* params, long doubleBufferIndex, AsioBool directProcess);
};

struct IAsioDriver : public IUnknown {
    virtual AsioBool init(void* sysHandle) = 0;
    virtual void getDriverName(char* name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char* string) = 0;
    virtual AsioError start() = 0;
    virtual AsioError stop() = 0;
    virtual AsioError getChannels(long* numInputChannels, long* numOutputChannels) = 0;
    virtual AsioError getLatencies(long* inputLatency, long* outputLatency) = 0;
    virtual AsioError getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
    virtual AsioError canSampleRate(double sampleRate) = 0;
    virtual AsioError getSampleRate(double* sampleRate) = 0;
    virtual AsioError setSampleRate(double sampleRate) = 0;
    virtual AsioError getClockSources(AsioClockSource* clocks, long* numSources) = 0;
    virtual AsioError setClockSource(long reference) = 0;
    virtual AsioError getSamplePosition(int64_t* sPos, int64_t* tStamp) = 0;
    virtual AsioError getChannelInfo(AsioChannelInfo* info) = 0;
    virtual AsioError createBuffers(AsioBufferInfo* bufferInfos, long numChannels,
                                    long bufferSize, AsioCallbacks* callbacks) = 0;
    virtual AsioError disposeBuffers() = 0;
    virtual AsioError controlPanel() = 0;
    virtual AsioError future(long selector, void* opt) = 0;
    virtual AsioError outputReady() = 0;
};

AsioBackend* g_activeAsioInstance = nullptr;
AsioCallbacks g_asioCallbacks{};

void asioBufferSwitchThunk(long doubleBufferIndex, AsioBool /*directProcess*/) {
    if (g_activeAsioInstance) {
        g_activeAsioInstance->handleBufferSwitch(doubleBufferIndex);
    }
}

void asioSampleRateChangedThunk(double /*sRate*/) {}

long asioMessageThunk(long selector, long /*value*/, void* /*message*/, double* /*opt*/) {
    if (selector == 1) return 1;
    if (selector == 2) return 2;
    return 0;
}

void* asioBufferSwitchTimeInfoThunk(void* params, long doubleBufferIndex, AsioBool directProcess) {
    asioBufferSwitchThunk(doubleBufferIndex, directProcess);
    return params;
}

} // namespace

AsioBackend::~AsioBackend() {
    stop();
}

std::vector<AsioDriverInfo> AsioBackend::enumerateDrivers() {
    std::vector<AsioDriverInfo> drivers;
    HKEY rootKey = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\ASIO", 0, KEY_READ, &rootKey) != ERROR_SUCCESS) {
        return drivers;
    }

    char subKeyName[256]{};
    DWORD index = 0;
    while (true) {
        DWORD nameLen = sizeof(subKeyName);
        if (RegEnumKeyExA(rootKey, index++, subKeyName, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY drvKey = nullptr;
        if (RegOpenKeyExA(rootKey, subKeyName, 0, KEY_READ, &drvKey) == ERROR_SUCCESS) {
            char clsidBuf[128]{};
            DWORD clsidLen = sizeof(clsidBuf);
            char descBuf[256]{};
            DWORD descLen = sizeof(descBuf);

            if (RegQueryValueExA(drvKey, "CLSID", nullptr, nullptr,
                                 reinterpret_cast<LPBYTE>(clsidBuf), &clsidLen) == ERROR_SUCCESS) {
                RegQueryValueExA(drvKey, "Description", nullptr, nullptr,
                                 reinterpret_cast<LPBYTE>(descBuf), &descLen);
                AsioDriverInfo info{};
                info.name        = subKeyName;
                info.clsidString = clsidBuf;
                info.description = descBuf[0] ? std::string(descBuf) : info.name;
                drivers.push_back(std::move(info));
            }
            RegCloseKey(drvKey);
        }
    }

    RegCloseKey(rootKey);
    return drivers;
}

bool AsioBackend::start(const AsioDriverInfo& driver, void* hostHwnd, RenderCallback callback, std::string& outError) {
    stop();
    if (!callback) {
        outError = "ASIO render callback is null.";
        return false;
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized_ = SUCCEEDED(comHr);

    int wideLen = MultiByteToWideChar(CP_UTF8, 0, driver.clsidString.c_str(), -1, nullptr, 0);
    if (wideLen <= 0) {
        outError = "Invalid ASIO CLSID string.";
        return false;
    }
    std::wstring wideClsid(static_cast<std::size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, driver.clsidString.c_str(), -1, wideClsid.data(), wideLen);

    CLSID clsid{};
    if (FAILED(CLSIDFromString(wideClsid.c_str(), &clsid))) {
        outError = "Failed to parse ASIO driver CLSID.";
        return false;
    }

    IAsioDriver* drv = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&drv))) || !drv) {
        outError = "Failed to instantiate ASIO COM driver: " + driver.name;
        return false;
    }
    driverObj_ = drv;

    if (!drv->init(hostHwnd)) {
        char errBuf[128]{};
        drv->getErrorMessage(errBuf);
        outError = std::string("ASIO init failed: ") + errBuf;
        stop();
        return false;
    }

    long minSz = 64, maxSz = 2048, prefSz = 256, gran = 0;
    drv->getBufferSize(&minSz, &maxSz, &prefSz, &gran);
    const uint32_t chosenFrames = static_cast<uint32_t>(std::clamp<long>(prefSz, 32, kMaxBlockSize));

    double sr = 48000.0;
    if (drv->getSampleRate(&sr) != kAsioOk || sr < 8000.0) {
        sr = 48000.0;
        drv->setSampleRate(sr);
    }

    AsioChannelInfo chInfo{};
    chInfo.channel = 0;
    chInfo.isInput = 0;
    if (drv->getChannelInfo(&chInfo) != kAsioOk || chInfo.type < kAsioSTInt16LSB ||
        chInfo.type > kAsioSTFloat32LSB) {
        outError = "Unsupported ASIO output format.";
        stop();
        return false;
    }
    AsioChannelInfo right{};
    right.channel = 1;
    if (drv->getChannelInfo(&right) != kAsioOk || right.type != chInfo.type) {
        outError = "ASIO requires two outputs with matching formats.";
        stop();
        return false;
    }
    outputSampleType_ = chInfo.type;

    auto* bufInfos = new AsioBufferInfo[2]{};
    bufInfos[0].isInput    = 0;
    bufInfos[0].channelNum = 0;
    bufInfos[1].isInput    = 0;
    bufInfos[1].channelNum = 1;
    bufferInfos_ = bufInfos;

    callback_ = std::move(callback);
    sampleRate_.store(sr, std::memory_order_release);
    bufferFrames_.store(chosenFrames, std::memory_order_release);
    activeDriverName_ = driver.name;

    g_activeAsioInstance = this;
    g_asioCallbacks.bufferSwitch         = &asioBufferSwitchThunk;
    g_asioCallbacks.sampleRateDidChange  = &asioSampleRateChangedThunk;
    g_asioCallbacks.asioMessage          = &asioMessageThunk;
    g_asioCallbacks.bufferSwitchTimeInfo = &asioBufferSwitchTimeInfoThunk;

    if (drv->createBuffers(bufInfos, 2, static_cast<long>(chosenFrames), &g_asioCallbacks) != kAsioOk) {
        outError = "ASIO createBuffers failed.";
        stop();
        return false;
    }

    running_.store(true, std::memory_order_release);
    if (drv->start() != kAsioOk) {
        outError = "ASIO driver start() failed.";
        stop();
        return false;
    }

    return true;
}

void AsioBackend::handleBufferSwitch(long doubleBufferIndex) noexcept {
    if (!running_.load(std::memory_order_acquire) || !bufferInfos_ || !callback_) return;

    const auto* bufInfos = static_cast<const AsioBufferInfo*>(bufferInfos_);
    const uint32_t frames = bufferFrames_.load(std::memory_order_acquire);
    const double sr = sampleRate_.load(std::memory_order_acquire);

    renderBuf_.clear(frames);
    callback_(renderBuf_, frames, sr);

    void* dstL = bufInfos[0].buffers[doubleBufferIndex & 1];
    void* dstR = bufInfos[1].buffers[doubleBufferIndex & 1];
    if (!dstL || !dstR) return;

    switch (outputSampleType_) {
        case kAsioSTFloat32LSB: {
            auto* l = static_cast<float*>(dstL);
            auto* r = static_cast<float*>(dstR);
            for (uint32_t i = 0; i < frames; ++i) {
                l[i] = std::clamp(renderBuf_.left[i], -1.0f, 1.0f);
                r[i] = std::clamp(renderBuf_.right[i], -1.0f, 1.0f);
            }
            break;
        }
        case kAsioSTInt16LSB: {
            auto* l = static_cast<int16_t*>(dstL);
            auto* r = static_cast<int16_t*>(dstR);
            for (uint32_t i = 0; i < frames; ++i) {
                l[i] = static_cast<int16_t>(std::clamp(renderBuf_.left[i], -1.0f, 1.0f) * 32767.0f);
                r[i] = static_cast<int16_t>(std::clamp(renderBuf_.right[i], -1.0f, 1.0f) * 32767.0f);
            }
            break;
        }
        case kAsioSTInt24LSB: {
            auto* l = static_cast<uint8_t*>(dstL);
            auto* r = static_cast<uint8_t*>(dstR);
            for (uint32_t i = 0; i < frames; ++i) {
                const int32_t sL = static_cast<int32_t>(std::clamp(renderBuf_.left[i], -1.0f, 1.0f) * 8388607.0f);
                const int32_t sR = static_cast<int32_t>(std::clamp(renderBuf_.right[i], -1.0f, 1.0f) * 8388607.0f);
                l[i * 3 + 0] = static_cast<uint8_t>(sL & 0xFF);
                l[i * 3 + 1] = static_cast<uint8_t>((sL >> 8) & 0xFF);
                l[i * 3 + 2] = static_cast<uint8_t>((sL >> 16) & 0xFF);
                r[i * 3 + 0] = static_cast<uint8_t>(sR & 0xFF);
                r[i * 3 + 1] = static_cast<uint8_t>((sR >> 8) & 0xFF);
                r[i * 3 + 2] = static_cast<uint8_t>((sR >> 16) & 0xFF);
            }
            break;
        }
        case kAsioSTInt32LSB:
        default: {
            auto* l = static_cast<int32_t*>(dstL);
            auto* r = static_cast<int32_t*>(dstR);
            for (uint32_t i = 0; i < frames; ++i) {
                l[i] = static_cast<int32_t>(std::clamp(renderBuf_.left[i], -1.0f, 1.0f) * 2147483647.0);
                r[i] = static_cast<int32_t>(std::clamp(renderBuf_.right[i], -1.0f, 1.0f) * 2147483647.0);
            }
            break;
        }
    }

    if (driverObj_) {
        static_cast<IAsioDriver*>(driverObj_)->outputReady();
    }
}

void AsioBackend::openControlPanel() {
    if (driverObj_) {
        static_cast<IAsioDriver*>(driverObj_)->controlPanel();
    }
}

void AsioBackend::stop() {
    running_.store(false, std::memory_order_release);
    if (g_activeAsioInstance == this) {
        g_activeAsioInstance = nullptr;
    }
    if (driverObj_) {
        auto* drv = static_cast<IAsioDriver*>(driverObj_);
        drv->stop();
        drv->disposeBuffers();
        drv->Release();
        driverObj_ = nullptr;
    }
    if (bufferInfos_) {
        delete[] static_cast<AsioBufferInfo*>(bufferInfos_);
        bufferInfos_ = nullptr;
    }
    activeDriverName_.clear();
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

} // namespace prgt::engine
