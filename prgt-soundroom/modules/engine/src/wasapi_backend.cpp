// File: modules/engine/src/wasapi_backend.cpp
// Purpose: WASAPI Shared & Exclusive low-latency playback plus WASAPI eCapture audio input thread
#include "prgt/engine/wasapi_backend.hpp"

#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <ksmedia.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace prgt::engine {

namespace {

template <typename T>
void safeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

bool isFloatFormat(const WAVEFORMATEX* wf) noexcept {
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        return true;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    }
    return false;
}

} // namespace

WasapiBackend::~WasapiBackend() {
    stopCapture();
    stop();
}

bool WasapiBackend::start(RenderCallback callback, std::string& outError, WasapiMode mode) {
    if (running_.load(std::memory_order_acquire)) {
        stop();
    }
    if (!callback) {
        outError = "Render callback must not be null.";
        return false;
    }

    callback_ = std::move(callback);
    running_.store(true, std::memory_order_release);
    exclusiveActive_.store(false, std::memory_order_release);

    audioThread_ = std::thread(&WasapiBackend::audioThreadProc, this, mode);
    return true;
}

void WasapiBackend::stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (audioThread_.joinable()) {
        audioThread_.join();
    }
    exclusiveActive_.store(false, std::memory_order_release);
}

bool WasapiBackend::startCapture(std::string& outError) {
    if (capturing_.load(std::memory_order_acquire)) {
        return true;
    }
    captureFifo_.clear();
    capturing_.store(true, std::memory_order_release);
    captureThread_ = std::thread(&WasapiBackend::captureThreadProc, this);
    (void)outError;
    return true;
}

void WasapiBackend::stopCapture() {
    if (!capturing_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (captureThread_.joinable()) {
        captureThread_.join();
    }
}

void WasapiBackend::drainCapturedAudio(std::vector<float>& outLeft, std::vector<float>& outRight) noexcept {
    StereoFrame frame{};
    while (captureFifo_.pop(frame)) {
        outLeft.push_back(frame.left);
        outRight.push_back(frame.right);
    }
}

void WasapiBackend::audioThreadProc(WasapiMode requestedMode) {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comOwned = SUCCEEDED(comHr);

    DWORD mmcssTaskIndex = 0;
    HANDLE mmcssHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIndex);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioRenderClient* renderClient = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;
    HANDLE bufferReadyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    StereoBuffer renderBuf{};

    do {
        if (!bufferReadyEvent) break;

        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator)))) {
            break;
        }
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
            break;
        }
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(&audioClient)))) {
            break;
        }
        if (FAILED(audioClient->GetMixFormat(&mixFormat))) {
            break;
        }

        REFERENCE_TIME defaultPeriod = 0;
        REFERENCE_TIME minPeriod = 0;
        audioClient->GetDevicePeriod(&defaultPeriod, &minPeriod);

        bool initialized = false;
        if (requestedMode == WasapiMode::Exclusive) {
            // Try lowest-latency exclusive mode with minPeriod
            WAVEFORMATEX pcm16{};
            pcm16.wFormatTag      = WAVE_FORMAT_PCM;
            pcm16.nChannels       = 2;
            pcm16.nSamplesPerSec  = mixFormat->nSamplesPerSec;
            pcm16.wBitsPerSample  = 16;
            pcm16.nBlockAlign     = 4;
            pcm16.nAvgBytesPerSec = pcm16.nSamplesPerSec * pcm16.nBlockAlign;

            const WAVEFORMATEX* exclFmt = mixFormat;
            if (audioClient->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, mixFormat, nullptr) != S_OK) {
                if (audioClient->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &pcm16, nullptr) == S_OK) {
                    exclFmt = &pcm16;
                }
            }

            HRESULT exHr = audioClient->Initialize(
                AUDCLNT_SHAREMODE_EXCLUSIVE,
                AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                minPeriod, minPeriod, exclFmt, nullptr);

            if (exHr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                UINT32 alignedFrames = 0;
                if (SUCCEEDED(audioClient->GetBufferSize(&alignedFrames))) {
                    const REFERENCE_TIME alignedDur = static_cast<REFERENCE_TIME>(
                        (10000000.0 * alignedFrames) / static_cast<double>(exclFmt->nSamplesPerSec) + 0.5);
                    safeRelease(audioClient);
                    if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                   reinterpret_cast<void**>(&audioClient)))) {
                        exHr = audioClient->Initialize(
                            AUDCLNT_SHAREMODE_EXCLUSIVE,
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            alignedDur, alignedDur, exclFmt, nullptr);
                    }
                }
            }

            if (SUCCEEDED(exHr)) {
                if (exclFmt == &pcm16) {
                    *mixFormat = pcm16;
                }
                initialized = true;
                exclusiveActive_.store(true, std::memory_order_release);
            } else {
                // Clean re-activation for fallback to Shared mode
                safeRelease(audioClient);
                if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(&audioClient)))) {
                    break;
                }
            }
        }

        if (!initialized) {
            if (FAILED(audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                               AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                               defaultPeriod, 0, mixFormat, nullptr))) {
                break;
            }
        }

        if (FAILED(audioClient->SetEventHandle(bufferReadyEvent))) {
            break;
        }

        UINT32 totalBufferFrames = 0;
        if (FAILED(audioClient->GetBufferSize(&totalBufferFrames))) {
            break;
        }

        if (FAILED(audioClient->GetService(__uuidof(IAudioRenderClient),
                                           reinterpret_cast<void**>(&renderClient)))) {
            break;
        }

        sampleRate_.store(static_cast<double>(mixFormat->nSamplesPerSec), std::memory_order_release);
        bufferFrames_.store(totalBufferFrames, std::memory_order_release);

        const bool useFloat = isFloatFormat(mixFormat);
        const bool isExclusive = exclusiveActive_.load(std::memory_order_acquire);
        const uint16_t channels = mixFormat->nChannels;
        const double sr = static_cast<double>(mixFormat->nSamplesPerSec);

        BYTE* initData = nullptr;
        if (SUCCEEDED(renderClient->GetBuffer(totalBufferFrames, &initData))) {
            renderClient->ReleaseBuffer(totalBufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
        }

        if (FAILED(audioClient->Start())) {
            break;
        }

        while (running_.load(std::memory_order_acquire)) {
            const DWORD waitRes = WaitForSingleObject(bufferReadyEvent, 50);
            if (waitRes != WAIT_OBJECT_0) {
                continue;
            }

            UINT32 availableFrames = totalBufferFrames;
            if (!isExclusive) {
                UINT32 paddingFrames = 0;
                if (FAILED(audioClient->GetCurrentPadding(&paddingFrames))) {
                    break;
                }
                availableFrames = totalBufferFrames - paddingFrames;
            }
            if (availableFrames == 0) {
                continue;
            }

            BYTE* outBytes = nullptr;
            if (FAILED(renderClient->GetBuffer(availableFrames, &outBytes))) {
                break;
            }

            uint32_t processed = 0;
            while (processed < availableFrames) {
                const uint32_t chunk = std::min<uint32_t>(availableFrames - processed, kMaxBlockSize);
                renderBuf.clear(chunk);
                callback_(renderBuf, chunk, sr);

                if (useFloat) {
                    auto* dst = reinterpret_cast<float*>(outBytes) + (processed * channels);
                    for (uint32_t i = 0; i < chunk; ++i) {
                        const float l = std::clamp(renderBuf.left[i], -1.0f, 1.0f);
                        const float r = std::clamp(renderBuf.right[i], -1.0f, 1.0f);
                        dst[i * channels + 0] = l;
                        if (channels > 1) dst[i * channels + 1] = r;
                        for (uint16_t c = 2; c < channels; ++c) dst[i * channels + c] = 0.0f;
                    }
                } else {
                    auto* dst = reinterpret_cast<int16_t*>(outBytes) + (processed * channels);
                    for (uint32_t i = 0; i < chunk; ++i) {
                        const float l = std::clamp(renderBuf.left[i], -1.0f, 1.0f);
                        const float r = std::clamp(renderBuf.right[i], -1.0f, 1.0f);
                        dst[i * channels + 0] = static_cast<int16_t>(l * 32767.0f);
                        if (channels > 1) dst[i * channels + 1] = static_cast<int16_t>(r * 32767.0f);
                        for (uint16_t c = 2; c < channels; ++c) dst[i * channels + c] = 0;
                    }
                }
                processed += chunk;
            }

            renderClient->ReleaseBuffer(availableFrames, 0);
        }

        audioClient->Stop();
    } while (false);

    if (mixFormat) CoTaskMemFree(mixFormat);
    safeRelease(renderClient);
    safeRelease(audioClient);
    safeRelease(device);
    safeRelease(enumerator);
    if (bufferReadyEvent) CloseHandle(bufferReadyEvent);
    if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
    if (comOwned) CoUninitialize();

    running_.store(false, std::memory_order_release);
}

void WasapiBackend::captureThreadProc() {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comOwned = SUCCEEDED(comHr);

    DWORD mmcssTaskIndex = 0;
    HANDLE mmcssHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIndex);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioCaptureClient* captureClient = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;

    do {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator)))) {
            break;
        }
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device))) {
            break;
        }
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(&audioClient)))) {
            break;
        }
        if (FAILED(audioClient->GetMixFormat(&mixFormat))) {
            break;
        }

        REFERENCE_TIME hnsRequested = 200000; // 20 ms capture ring
        if (FAILED(audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, hnsRequested, 0, mixFormat, nullptr))) {
            break;
        }
        if (FAILED(audioClient->GetService(__uuidof(IAudioCaptureClient),
                                           reinterpret_cast<void**>(&captureClient)))) {
            break;
        }

        captureSampleRate_.store(static_cast<double>(mixFormat->nSamplesPerSec), std::memory_order_release);
        const bool useFloat = isFloatFormat(mixFormat);
        const uint16_t channels = mixFormat->nChannels;

        if (FAILED(audioClient->Start())) {
            break;
        }

        while (capturing_.load(std::memory_order_acquire)) {
            Sleep(5);
            UINT32 packetLength = 0;
            while (SUCCEEDED(captureClient->GetNextPacketSize(&packetLength)) && packetLength > 0) {
                BYTE* data = nullptr;
                UINT32 numFrames = 0;
                DWORD flags = 0;
                if (FAILED(captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr))) {
                    break;
                }

                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                for (UINT32 i = 0; i < numFrames; ++i) {
                    StereoFrame sf{};
                    if (!silent && data) {
                        if (useFloat) {
                            const auto* src = reinterpret_cast<const float*>(data) + i * channels;
                            sf.left  = src[0];
                            sf.right = (channels > 1) ? src[1] : src[0];
                        } else {
                            const auto* src = reinterpret_cast<const int16_t*>(data) + i * channels;
                            sf.left  = static_cast<float>(src[0]) / 32768.0f;
                            sf.right = (channels > 1) ? (static_cast<float>(src[1]) / 32768.0f) : sf.left;
                        }
                    }
                    captureFifo_.push(sf);
                }

                captureClient->ReleaseBuffer(numFrames);
            }
        }

        audioClient->Stop();
    } while (false);

    if (mixFormat) CoTaskMemFree(mixFormat);
    safeRelease(captureClient);
    safeRelease(audioClient);
    safeRelease(device);
    safeRelease(enumerator);
    if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
    if (comOwned) CoUninitialize();

    capturing_.store(false, std::memory_order_release);
}

} // namespace prgt::engine
