#include "prgt/engine/asio_backend.hpp"

#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

namespace {

// Binary-compatible Steinberg ASIO 2.3 COM vtable structures (Windows x64)
using ASIOBool = long;
using ASIOError = long;
using ASIOSampleRate = double;

constexpr ASIOError kASE_OK = 0;
constexpr ASIOError kASE_SUCCESS = 0x3f4847a0L;

enum ASIOSampleType : long {
    ASIOSTInt16LSB   = 16,
    ASIOSTInt24LSB   = 17,
    ASIOSTInt32LSB   = 18,
    ASIOSTFloat32LSB = 19,
    ASIOSTFloat64LSB = 20
};

struct ASIOChannelInfo {
    long channel;
    ASIOBool isInput;
    ASIOBool isActive;
    long channelGroup;
    ASIOSampleType type;
    char name[32];
};

struct ASIOBufferInfo {
    ASIOBool isInput;
    long channelNum;
    void* buffers[2];
};

struct ASIOTime;

struct ASIOCallbacks {
    void (*bufferSwitch)(long doubleBufferIndex, ASIOBool directProcess);
    void (*sampleRateDidChange)(ASIOSampleRate sRate);
    long (*asioMessage)(long selector, long value, void* message, double* opt);
    ASIOTime* (*bufferSwitchTimeInfo)(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess);
};

struct IASIO : public IUnknown {
    virtual ASIOBool init(void* sysHandle) = 0;
    virtual void getDriverName(char* name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char* string) = 0;
    virtual ASIOError start() = 0;
    virtual ASIOError stop() = 0;
    virtual ASIOError getChannels(long* numInputChannels, long* numOutputChannels) = 0;
    virtual ASIOError getLatencies(long* inputLatency, long* outputLatency) = 0;
    virtual ASIOError getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
    virtual ASIOError canSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getSampleRate(ASIOSampleRate* sampleRate) = 0;
    virtual ASIOError setSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getClockSources(void* clocks, long* numSources) = 0;
    virtual ASIOError setClockSource(long reference) = 0;
    virtual ASIOError getSamplePosition(void* sPos, void* tStamp) = 0;
    virtual ASIOError getChannelInfo(ASIOChannelInfo* info) = 0;
    virtual ASIOError createBuffers(ASIOBufferInfo* bufferInfos, long numChannels, long bufferSize, ASIOCallbacks* callbacks) = 0;
    virtual ASIOError disposeBuffers() = 0;
    virtual ASIOError controlPanel() = 0;
    virtual ASIOError future(long selector, void* opt) = 0;
    virtual ASIOError outputReady() = 0;
};

struct AsioGlobalState {
    prgt::AsioBackend::RenderFn renderFn;
    ASIOBufferInfo outBuffers[2]{};
    ASIOSampleType sampleTypes[2]{ASIOSTInt32LSB, ASIOSTInt32LSB};
    long bufferSize = 256;
    prgt::AudioBuffer workBuf;
    IASIO* driver = nullptr;
};

AsioGlobalState g_asio;

void writeAsioChannel(void* dst, ASIOSampleType type, const float* src, long frames) {
    if (!dst || !src) return;
    switch (type) {
        case ASIOSTFloat32LSB: {
            float* out = static_cast<float*>(dst);
            std::memcpy(out, src, static_cast<size_t>(frames) * sizeof(float));
            break;
        }
        case ASIOSTFloat64LSB: {
            double* out = static_cast<double*>(dst);
            for (long i = 0; i < frames; ++i) out[i] = static_cast<double>(src[i]);
            break;
        }
        case ASIOSTInt16LSB: {
            int16_t* out = static_cast<int16_t*>(dst);
            for (long i = 0; i < frames; ++i) {
                out[i] = static_cast<int16_t>(prgt::clampf(src[i], -1.0f, 1.0f) * 32767.0f);
            }
            break;
        }
        case ASIOSTInt24LSB: {
            uint8_t* out = static_cast<uint8_t*>(dst);
            for (long i = 0; i < frames; ++i) {
                const int32_t v = static_cast<int32_t>(prgt::clampf(src[i], -1.0f, 1.0f) * 8388607.0f);
                out[i * 3 + 0] = static_cast<uint8_t>(v & 0xFF);
                out[i * 3 + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
                out[i * 3 + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
            }
            break;
        }
        case ASIOSTInt32LSB:
        default: {
            int32_t* out = static_cast<int32_t*>(dst);
            for (long i = 0; i < frames; ++i) {
                out[i] = static_cast<int32_t>(prgt::clampf(src[i], -1.0f, 1.0f) * 2147483647.0f);
            }
            break;
        }
    }
}

void asioBufferSwitch(long doubleBufferIndex, ASIOBool) {
    if (!g_asio.renderFn) return;
    const size_t n = static_cast<size_t>(g_asio.bufferSize);
    if (g_asio.workBuf.frames() != n) g_asio.workBuf.resize(n);
    g_asio.workBuf.clear();
    g_asio.renderFn(g_asio.workBuf);
    writeAsioChannel(g_asio.outBuffers[0].buffers[doubleBufferIndex], g_asio.sampleTypes[0],
                     g_asio.workBuf.left.data(), g_asio.bufferSize);
    writeAsioChannel(g_asio.outBuffers[1].buffers[doubleBufferIndex], g_asio.sampleTypes[1],
                     g_asio.workBuf.right.data(), g_asio.bufferSize);
    if (g_asio.driver) g_asio.driver->outputReady();
}

void asioSampleRateChanged(ASIOSampleRate) {}

long asioMessageCallback(long selector, long value, void*, double*) {
    // kAsioSelectorSupported = 1, kAsioEngineVersion = 2
    if (selector == 1) return (value == 1 || value == 2) ? 1 : 0;
    if (selector == 2) return 2;
    return 0;
}

ASIOTime* asioBufferSwitchTimeInfo(ASIOTime* params, long idx, ASIOBool direct) {
    asioBufferSwitch(idx, direct);
    return params;
}

ASIOCallbacks g_asioCallbacks = {
    &asioBufferSwitch,
    &asioSampleRateChanged,
    &asioMessageCallback,
    &asioBufferSwitchTimeInfo
};

} // namespace
#endif

namespace prgt {

AsioBackend::AsioBackend() = default;

AsioBackend::~AsioBackend() {
    stopAndClose();
}

std::vector<AsioDriverInfo> AsioBackend::enumerateDrivers() {
    std::vector<AsioDriverInfo> drivers;
#ifdef _WIN32
    HKEY rootKey = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\ASIO", 0, KEY_READ, &rootKey) != ERROR_SUCCESS) {
        return drivers;
    }
    char subKeyName[256];
    DWORD idx = 0;
    while (true) {
        DWORD nameLen = sizeof(subKeyName);
        if (RegEnumKeyExA(rootKey, idx++, subKeyName, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY drvKey = nullptr;
        if (RegOpenKeyExA(rootKey, subKeyName, 0, KEY_READ, &drvKey) == ERROR_SUCCESS) {
            char clsidBuf[128] = {};
            char descBuf[256] = {};
            DWORD clsidSz = sizeof(clsidBuf);
            DWORD descSz = sizeof(descBuf);
            RegQueryValueExA(drvKey, "CLSID", nullptr, nullptr, reinterpret_cast<LPBYTE>(clsidBuf), &clsidSz);
            RegQueryValueExA(drvKey, "Description", nullptr, nullptr, reinterpret_cast<LPBYTE>(descBuf), &descSz);
            if (clsidBuf[0] != '\0') {
                AsioDriverInfo info;
                info.name = subKeyName;
                info.clsid = clsidBuf;
                info.description = descBuf[0] ? descBuf : subKeyName;
                drivers.push_back(std::move(info));
            }
            RegCloseKey(drvKey);
        }
    }
    RegCloseKey(rootKey);
#endif
    return drivers;
}

bool AsioBackend::openAndStart(const std::string& driverClsid,
                               double preferredSampleRate,
                               RenderFn renderFn) {
    stopAndClose();
    renderFn_ = std::move(renderFn);
#ifdef _WIN32
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized_ = SUCCEEDED(hr);

    std::wstring wClsid(driverClsid.begin(), driverClsid.end());
    CLSID clsid{};
    if (FAILED(CLSIDFromString(wClsid.c_str(), &clsid))) {
        lastError_ = "Invalid ASIO driver CLSID";
        return false;
    }

    IASIO* drv = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&drv))) || !drv) {
        lastError_ = "Failed to instantiate ASIO COM driver";
        return false;
    }

    if (!drv->init(GetDesktopWindow())) {
        char errBuf[128] = {};
        drv->getErrorMessage(errBuf);
        lastError_ = errBuf[0] ? errBuf : "ASIO init() failed";
        drv->Release();
        return false;
    }

    char drvName[64] = {};
    drv->getDriverName(drvName);
    activeDriverName_ = drvName[0] ? drvName : "ASIO Driver";

    long numIn = 0, numOut = 0;
    if (drv->getChannels(&numIn, &numOut) != kASE_OK || numOut < 2) {
        lastError_ = "ASIO driver has fewer than 2 output channels";
        drv->Release();
        return false;
    }

    if (drv->canSampleRate(preferredSampleRate) == kASE_OK) {
        drv->setSampleRate(preferredSampleRate);
    }
    double actualSr = preferredSampleRate;
    if (drv->getSampleRate(&actualSr) == kASE_OK && actualSr > 0.0) {
        sampleRate_ = actualSr;
    }

    long minSz = 64, maxSz = 2048, prefSz = 256, gran = 0;
    if (drv->getBufferSize(&minSz, &maxSz, &prefSz, &gran) != kASE_OK || prefSz <= 0) {
        prefSz = 256;
    }
    bufferFrames_ = static_cast<uint32_t>(prefSz);

    g_asio.renderFn = renderFn_;
    g_asio.bufferSize = prefSz;
    g_asio.driver = drv;
    g_asio.workBuf.resize(static_cast<size_t>(prefSz));

    for (int ch = 0; ch < 2; ++ch) {
        g_asio.outBuffers[ch].isInput = 0;
        g_asio.outBuffers[ch].channelNum = ch;
        g_asio.outBuffers[ch].buffers[0] = nullptr;
        g_asio.outBuffers[ch].buffers[1] = nullptr;

        ASIOChannelInfo ci{};
        ci.channel = ch;
        ci.isInput = 0;
        if (drv->getChannelInfo(&ci) == kASE_OK) {
            g_asio.sampleTypes[ch] = ci.type;
        }
    }

    if (drv->createBuffers(g_asio.outBuffers, 2, prefSz, &g_asioCallbacks) != kASE_OK) {
        lastError_ = "ASIO createBuffers() failed";
        drv->Release();
        return false;
    }
    buffersCreated_ = true;

    if (drv->start() != kASE_OK) {
        lastError_ = "ASIO start() failed";
        drv->disposeBuffers();
        buffersCreated_ = false;
        drv->Release();
        return false;
    }

    driverPtr_ = drv;
    running_ = true;
    lastError_.clear();
    return true;
#else
    (void)driverClsid;
    (void)preferredSampleRate;
    lastError_ = "ASIO is Windows-only";
    return false;
#endif
}

void AsioBackend::stopAndClose() {
#ifdef _WIN32
    if (driverPtr_) {
        IASIO* drv = static_cast<IASIO*>(driverPtr_);
        if (running_) drv->stop();
        if (buffersCreated_) drv->disposeBuffers();
        drv->Release();
        driverPtr_ = nullptr;
    }
    g_asio.driver = nullptr;
    g_asio.renderFn = nullptr;
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
#endif
    running_ = false;
    buffersCreated_ = false;
}

void AsioBackend::openControlPanel() {
#ifdef _WIN32
    if (driverPtr_) {
        static_cast<IASIO*>(driverPtr_)->controlPanel();
    }
#endif
}

} // namespace prgt
