#include "prgt/engine/audio_engine.hpp"

#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#pragma comment(lib, "ole32.lib")
#endif

namespace prgt {

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine() {
    midi_.closeInputDevice();
    stopMicCapture();
    stop();
}

bool AudioEngine::start(AudioProcessCallback callback,
                        uint32_t preferredBufferFrames,
                        AudioBackendMode mode,
                        const std::string& asioDriverClsid) {
    if (running_.load()) return true;
    callback_ = std::move(callback);
    activeBufferFrames_.store(preferredBufferFrames);
    requestedMode_ = mode;
    requestedAsioClsid_ = asioDriverClsid;
    running_.store(true);

    if (mode == AudioBackendMode::Asio && !asioDriverClsid.empty()) {
        if (asio_.openAndStart(asioDriverClsid, activeSampleRate_.load(),
                               [this](AudioBuffer& buf) { runBlockInternal(buf); })) {
            activeMode_ = AudioBackendMode::Asio;
            activeSampleRate_.store(asio_.sampleRate());
            activeBufferFrames_.store(asio_.bufferFrames());
            {
                std::lock_guard<std::mutex> lock(transportMutex_);
                transport_.sampleRate = asio_.sampleRate();
            }
            {
                std::lock_guard<std::mutex> lock(backendMutex_);
                backendName_ = "ASIO " + asio_.activeDriverName();
            }
            return true;
        }
        requestedMode_ = AudioBackendMode::WasapiExclusive;
    }

    audioThread_ = std::thread(&AudioEngine::audioThreadMain, this);
    return true;
}

void AudioEngine::stop() {
    if (!running_.exchange(false)) return;
    asio_.stopAndClose();
    if (audioThread_.joinable()) audioThread_.join();
}

bool AudioEngine::switchBackend(AudioBackendMode mode, const std::string& asioDriverClsid) {
    auto savedCb = callback_;
    const uint32_t savedFrames = activeBufferFrames_.load();
    stop();
    return start(savedCb, savedFrames, mode, asioDriverClsid);
}

void AudioEngine::startMicCapture() {
    if (captureRunning_.exchange(true)) return;
    captureThread_ = std::thread(&AudioEngine::captureThreadMain, this);
}

void AudioEngine::stopMicCapture() {
    if (!captureRunning_.exchange(false)) return;
    if (captureThread_.joinable()) captureThread_.join();
    micHardwareActive_.store(false);
}

void AudioEngine::setPlaying(bool playing) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.playing = playing;
}

void AudioEngine::stopAndRewind() {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.playing = false;
    transport_.recording = false;
    transport_.currentTick = 0.0;
}

void AudioEngine::setRecording(bool recording) {
    {
        std::lock_guard<std::mutex> lock(transportMutex_);
        transport_.recording = recording;
    }
    if (recording) {
        edison_.startRecording(activeSampleRate_.load());
        startMicCapture();
    } else {
        edison_.stopRecording();
    }
}

void AudioEngine::setLooping(bool looping) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.looping = looping;
}

void AudioEngine::setMetronome(bool enabled, float volume) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.metronomeEnabled = enabled;
    transport_.metronomeVolume = clampf(volume, 0.0f, 1.0f);
}

void AudioEngine::setMode(PlaybackMode mode) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.mode = mode;
}

void AudioEngine::setBpm(double bpm) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.bpm = (std::max)(20.0, (std::min)(400.0, bpm));
}

void AudioEngine::setActivePattern(int patternIndex) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.activePatternIndex = (std::max)(0, patternIndex);
}

void AudioEngine::setCurrentTick(double tick) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.currentTick = (std::max)(0.0, tick);
}

void AudioEngine::setSwing(float swing) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.swing = clampf(swing, 0.0f, 0.5f);
}

void AudioEngine::setMasterVolume(float volume) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    transport_.masterVolume = clampf(volume, 0.0f, 1.5f);
}

void AudioEngine::pushLiveMidi(const MidiEvent& ev) {
    liveMidiQueue_.push(ev);
}

TransportState AudioEngine::getTransportSnapshot() const {
    std::lock_guard<std::mutex> lock(transportMutex_);
    return transport_;
}

EngineMetrics AudioEngine::getMetrics() const {
    EngineMetrics m;
    m.cpuLoadPercent = cpuLoad_.load();
    m.masterPeakL = peakL_.load();
    m.masterPeakR = peakR_.load();
    m.sampleRate = activeSampleRate_.load();
    m.bufferFrames = activeBufferFrames_.load();
    m.activeMode = activeMode_;
    {
        std::lock_guard<std::mutex> lock(backendMutex_);
        m.backendName = backendName_;
    }
    m.deviceRunning = running_.load();
    m.micCaptureActive = micHardwareActive_.load();
    return m;
}

void AudioEngine::copyScopeSamples(std::array<float, 256>& dst) const {
    std::lock_guard<std::mutex> lock(scopeMutex_);
    for (size_t i = 0; i < dst.size(); ++i) {
        dst[i] = scopeRing_[(scopeWriteIdx_ + i) % scopeRing_.size()];
    }
}

void AudioEngine::mixMetronome(AudioBuffer& out, const TransportState& snap, double startTick, double endTick) {
    if (!snap.metronomeEnabled || !snap.playing || endTick <= startTick) return;
    const double beatTicks = static_cast<double>(kPpq);
    const int prevBeat = static_cast<int>(std::floor(startTick / beatTicks));
    const int currBeat = static_cast<int>(std::floor(endTick / beatTicks));
    const bool triggerAtZero = (startTick == 0.0);
    if (currBeat > prevBeat || triggerAtZero) {
        const int beatNum = triggerAtZero ? 0 : currBeat;
        metroFreq_ = (beatNum % 4 == 0) ? 1680.0f : 1120.0f; // accented downbeat woodblock
        metroEnv_ = snap.metronomeVolume;
        metroPhase_ = 0.0;
    }

    const float decay = std::exp(-1.0f / static_cast<float>((std::max)(1.0, snap.sampleRate * 0.022)));
    for (size_t i = 0; i < out.frames(); ++i) {
        if (metroEnv_ < 1e-4f) break;
        const float s = static_cast<float>(std::sin(metroPhase_)) * metroEnv_;
        out.left[i] += s;
        out.right[i] += s;
        metroPhase_ += kTwoPi * static_cast<double>(metroFreq_) / snap.sampleRate;
        if (metroPhase_ > kTwoPi) metroPhase_ -= kTwoPi;
        metroEnv_ *= decay;
    }
}

void AudioEngine::runBlockInternal(AudioBuffer& buffer) {
    auto t0 = std::chrono::steady_clock::now();
    processBlock(buffer, callback_);
    auto t1 = std::chrono::steady_clock::now();

    const double sr = activeSampleRate_.load();
    const double budgetUs = (static_cast<double>(buffer.frames()) / sr) * 1e6;
    const double elapsedUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const float load = budgetUs > 0.0 ? static_cast<float>((elapsedUs / budgetUs) * 100.0) : 0.0f;
    cpuLoad_.store(cpuLoad_.load() * 0.85f + clampf(load, 0.0f, 100.0f) * 0.15f);

    float maxL = 0.0f, maxR = 0.0f;
    for (size_t i = 0; i < buffer.frames(); ++i) {
        maxL = (std::max)(maxL, std::fabs(buffer.left[i]));
        maxR = (std::max)(maxR, std::fabs(buffer.right[i]));
    }
    peakL_.store((std::max)(maxL, peakL_.load() * 0.90f));
    peakR_.store((std::max)(maxR, peakR_.load() * 0.90f));

    // Continuous 60-second retrospective Audio Logger tap
    audioLogger_.pushStereo(buffer.left.data(), buffer.right.data(), buffer.frames());

    if (edison_.isRecording() && (edison_.recordInternalMaster || !micHardwareActive_.load())) {
        edison_.pushInputBlock(buffer.left.data(), buffer.right.data(), buffer.frames());
    }

    {
        std::lock_guard<std::mutex> lock(scopeMutex_);
        const size_t step = (std::max)(size_t(1), buffer.frames() / 32);
        for (size_t i = 0; i < buffer.frames(); i += step) {
            scopeRing_[scopeWriteIdx_] = 0.5f * (buffer.left[i] + buffer.right[i]);
            scopeWriteIdx_ = (scopeWriteIdx_ + 1) % scopeRing_.size();
        }
    }
}

void AudioEngine::processBlock(AudioBuffer& outBuffer, AudioProcessCallback& callback) {
    outBuffer.clear();

    TransportState snap;
    double startTick = 0.0;
    double endTick = 0.0;

    {
        std::lock_guard<std::mutex> lock(transportMutex_);
        snap = transport_;
        startTick = transport_.currentTick;
        if (transport_.playing) {
            const double seconds = static_cast<double>(outBuffer.frames()) / transport_.sampleRate;
            const double ticksPerSec = (transport_.bpm / 60.0) * static_cast<double>(kPpq);
            endTick = startTick + seconds * ticksPerSec;
            transport_.currentTick = endTick;
        } else {
            endTick = startTick;
        }
    }

    std::vector<MidiEvent> liveEvents;
    MidiEvent ev;
    while (liveMidiQueue_.pop(ev)) liveEvents.push_back(ev);

    if (callback) {
        callback(outBuffer, snap, startTick, endTick, liveEvents);
    }

    mixMetronome(outBuffer, snap, startTick, endTick);

    const float mv = snap.masterVolume;
    for (size_t i = 0; i < outBuffer.frames(); ++i) {
        outBuffer.left[i] = clampf(outBuffer.left[i] * mv, -1.0f, 1.0f);
        outBuffer.right[i] = clampf(outBuffer.right[i] * mv, -1.0f, 1.0f);
    }
}

void AudioEngine::captureThreadMain() {
#ifdef _WIN32
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioCaptureClient* captureClient = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;

    if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) &&
            SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device)) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(&audioClient))) &&
            SUCCEEDED(audioClient->GetMixFormat(&mixFormat)) &&
            SUCCEEDED(audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 200000, 0, mixFormat, nullptr)) &&
            SUCCEEDED(audioClient->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&captureClient))) &&
            SUCCEEDED(audioClient->Start())) {

            micHardwareActive_.store(true);
            const bool isFloat = (mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                (mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFormat->wBitsPerSample == 32);
            const uint16_t ch = mixFormat->nChannels;
            std::vector<float> capL, capR;

            while (captureRunning_.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                UINT32 packetLength = 0;
                while (SUCCEEDED(captureClient->GetNextPacketSize(&packetLength)) && packetLength > 0) {
                    BYTE* data = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr))) break;
                    capL.resize(numFrames); capR.resize(numFrames);
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                        std::fill(capL.begin(), capL.end(), 0.0f);
                        std::fill(capR.begin(), capR.end(), 0.0f);
                    } else if (isFloat) {
                        const float* src = reinterpret_cast<const float*>(data);
                        for (UINT32 i = 0; i < numFrames; ++i) {
                            capL[i] = src[i * ch];
                            capR[i] = (ch >= 2) ? src[i * ch + 1] : capL[i];
                        }
                    } else {
                        const int16_t* src = reinterpret_cast<const int16_t*>(data);
                        for (UINT32 i = 0; i < numFrames; ++i) {
                            capL[i] = src[i * ch] / 32768.0f;
                            capR[i] = (ch >= 2) ? (src[i * ch + 1] / 32768.0f) : capL[i];
                        }
                    }
                    if (!edison_.recordInternalMaster) edison_.pushInputBlock(capL.data(), capR.data(), numFrames);
                    captureClient->ReleaseBuffer(numFrames);
                }
            }
            audioClient->Stop();
            micHardwareActive_.store(false);
        }
    }
    if (mixFormat) CoTaskMemFree(mixFormat);
    if (captureClient) captureClient->Release();
    if (audioClient) audioClient->Release();
    if (device) device->Release();
    if (enumerator) enumerator->Release();
    CoUninitialize();
#else
    while (captureRunning_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
#endif
}

void AudioEngine::audioThreadMain() {
#ifdef _WIN32
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioRenderClient* renderClient = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;
    HANDLE bufferEvent = nullptr;
    bool wasapiReady = false;

    if ((SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) &&
        requestedMode_ != AudioBackendMode::SoftwareFallback) {
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) &&
            SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(&audioClient))) &&
            SUCCEEDED(audioClient->GetMixFormat(&mixFormat))) {

            bool initialized = false, isExclusive = false;
            if (requestedMode_ == AudioBackendMode::WasapiExclusive) {
                REFERENCE_TIME defPeriod = 0, minPeriod = 0;
                audioClient->GetDevicePeriod(&defPeriod, &minPeriod);
                if (defPeriod <= 0) defPeriod = 100000;
                WAVEFORMATEX* closest = nullptr;
                WAVEFORMATEX* exclFmt = mixFormat;
                if (audioClient->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, mixFormat, &closest) != S_OK && closest) {
                    exclFmt = closest;
                }
                HRESULT initHr = audioClient->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                         defPeriod, defPeriod, exclFmt, nullptr);
                if (initHr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                    UINT32 alignedFrames = 0;
                    audioClient->GetBufferSize(&alignedFrames);
                    audioClient->Release(); audioClient = nullptr;
                    if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                   reinterpret_cast<void**>(&audioClient)))) {
                        const REFERENCE_TIME alignedDur = static_cast<REFERENCE_TIME>(
                            (10000000.0 * alignedFrames / exclFmt->nSamplesPerSec) + 0.5);
                        initHr = audioClient->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                         alignedDur, alignedDur, exclFmt, nullptr);
                    }
                }
                if (SUCCEEDED(initHr)) {
                    if (closest && exclFmt == closest) { CoTaskMemFree(mixFormat); mixFormat = closest; closest = nullptr; }
                    initialized = true; isExclusive = true;
                }
                if (closest) CoTaskMemFree(closest);
            }

            if (!initialized && audioClient) {
                if (SUCCEEDED(audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                      200000, 0, mixFormat, nullptr))) {
                    initialized = true; isExclusive = false;
                }
            }

            if (initialized && audioClient) {
                bufferEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                if (bufferEvent && SUCCEEDED(audioClient->SetEventHandle(bufferEvent)) &&
                    SUCCEEDED(audioClient->GetService(__uuidof(IAudioRenderClient),
                                                      reinterpret_cast<void**>(&renderClient)))) {
                    UINT32 bufferFrameCount = 0;
                    audioClient->GetBufferSize(&bufferFrameCount);
                    activeSampleRate_.store(static_cast<double>(mixFormat->nSamplesPerSec));
                    activeBufferFrames_.store(bufferFrameCount);
                    activeMode_ = isExclusive ? AudioBackendMode::WasapiExclusive : AudioBackendMode::WasapiShared;
                    {
                        std::lock_guard<std::mutex> lock(transportMutex_);
                        transport_.sampleRate = static_cast<double>(mixFormat->nSamplesPerSec);
                    }
                    if (SUCCEEDED(audioClient->Start())) {
                        {
                            std::lock_guard<std::mutex> lock(backendMutex_);
                            backendName_ = std::string(isExclusive ? "WASAPI Exclusive " : "WASAPI Shared ")
                                + std::to_string(mixFormat->nSamplesPerSec / 1000) + "kHz";
                        }
                        wasapiReady = true;
                        AudioBuffer workBuf(bufferFrameCount);
                        const bool isFloat = (mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                            (mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFormat->wBitsPerSample == 32);

                        while (running_.load()) {
                            WaitForSingleObject(bufferEvent, 50);
                            UINT32 avail = bufferFrameCount;
                            if (!isExclusive) {
                                UINT32 padding = 0;
                                if (FAILED(audioClient->GetCurrentPadding(&padding))) continue;
                                avail = bufferFrameCount - padding;
                            }
                            if (avail == 0) continue;
                            BYTE* data = nullptr;
                            if (SUCCEEDED(renderClient->GetBuffer(avail, &data))) {
                                if (workBuf.frames() != avail) workBuf.resize(avail);
                                runBlockInternal(workBuf);
                                const uint16_t ch = mixFormat->nChannels;
                                if (isFloat) {
                                    float* out = reinterpret_cast<float*>(data);
                                    for (UINT32 i = 0; i < avail; ++i) {
                                        if (ch >= 2) {
                                            out[i * ch + 0] = workBuf.left[i];
                                            out[i * ch + 1] = workBuf.right[i];
                                            for (uint16_t c = 2; c < ch; ++c) out[i * ch + c] = 0.0f;
                                        } else out[i] = 0.5f * (workBuf.left[i] + workBuf.right[i]);
                                    }
                                } else {
                                    int16_t* out = reinterpret_cast<int16_t*>(data);
                                    for (UINT32 i = 0; i < avail; ++i) {
                                        const int16_t l = static_cast<int16_t>(clampf(workBuf.left[i], -1.0f, 1.0f) * 32767.0f);
                                        const int16_t r = static_cast<int16_t>(clampf(workBuf.right[i], -1.0f, 1.0f) * 32767.0f);
                                        if (ch >= 2) {
                                            out[i * ch + 0] = l; out[i * ch + 1] = r;
                                            for (uint16_t c = 2; c < ch; ++c) out[i * ch + c] = 0;
                                        } else out[i] = static_cast<int16_t>((static_cast<int>(l) + static_cast<int>(r)) / 2);
                                    }
                                }
                                renderClient->ReleaseBuffer(avail, 0);
                            }
                        }
                        audioClient->Stop();
                    }
                }
            }
        }
    }
    if (bufferEvent) CloseHandle(bufferEvent);
    if (mixFormat) CoTaskMemFree(mixFormat);
    if (renderClient) renderClient->Release();
    if (audioClient) audioClient->Release();
    if (device) device->Release();
    if (enumerator) enumerator->Release();
    CoUninitialize();
    if (wasapiReady) return;
#endif

    activeMode_ = AudioBackendMode::SoftwareFallback;
    {
        std::lock_guard<std::mutex> lock(backendMutex_);
        backendName_ = "WASAPI Soft 48kHz";
    }
    const uint32_t block = activeBufferFrames_.load();
    AudioBuffer workBuf(block);
    while (running_.load()) {
        runBlockInternal(workBuf);
        const double ms = (static_cast<double>(block) / activeSampleRate_.load()) * 1000.0;
        std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int64_t>(ms * 1000.0)));
    }
}

bool AudioEngine::exportWav(const std::string& filePath,
                            double durationSeconds,
                            AudioProcessCallback callback,
                            double sampleRate,
                            uint32_t blockSize,
                            uint16_t bitsPerSample) {
    if (bitsPerSample != 16 && bitsPerSample != 24) bitsPerSample = 24;
    const uint32_t totalFrames = static_cast<uint32_t>((std::max)(0.1, durationSeconds) * sampleRate);
    std::ofstream out(filePath, std::ios::binary);
    if (!out) return false;

    const uint16_t channels = 2;
    const uint16_t bytesPerSample = bitsPerSample / 8;
    const uint32_t sr32 = static_cast<uint32_t>(sampleRate);
    const uint32_t byteRate = sr32 * channels * bytesPerSample;
    const uint16_t blockAlign = channels * bytesPerSample;
    const uint32_t dataBytes = totalFrames * blockAlign;
    const uint32_t riffSize = 36 + dataBytes;
    const uint32_t fmtSize = 16;
    const uint16_t audioFormat = 1;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffSize), 4);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    out.write(reinterpret_cast<const char*>(&fmtSize), 4);
    out.write(reinterpret_cast<const char*>(&audioFormat), 2);
    out.write(reinterpret_cast<const char*>(&channels), 2);
    out.write(reinterpret_cast<const char*>(&sr32), 4);
    out.write(reinterpret_cast<const char*>(&byteRate), 4);
    out.write(reinterpret_cast<const char*>(&blockAlign), 2);
    out.write(reinterpret_cast<const char*>(&bitsPerSample), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataBytes), 4);

    TransportState savedState;
    {
        std::lock_guard<std::mutex> lock(transportMutex_);
        savedState = transport_;
        transport_.sampleRate = sampleRate;
        transport_.currentTick = 0.0;
        transport_.playing = true;
        transport_.metronomeEnabled = false;
    }

    AudioBuffer buf(blockSize);
    std::vector<uint8_t> rawBytes(blockSize * blockAlign);
    uint32_t written = 0;
    while (written < totalFrames) {
        const uint32_t chunk = (std::min)(blockSize, totalFrames - written);
        if (buf.frames() != chunk) buf.resize(chunk);
        processBlock(buf, callback);
        if (bitsPerSample == 16) {
            auto* pcm = reinterpret_cast<int16_t*>(rawBytes.data());
            for (uint32_t i = 0; i < chunk; ++i) {
                pcm[i * 2 + 0] = static_cast<int16_t>(clampf(buf.left[i], -1.0f, 1.0f) * 32767.0f);
                pcm[i * 2 + 1] = static_cast<int16_t>(clampf(buf.right[i], -1.0f, 1.0f) * 32767.0f);
            }
        } else {
            for (uint32_t i = 0; i < chunk; ++i) {
                const int32_t l = static_cast<int32_t>(clampf(buf.left[i], -1.0f, 1.0f) * 8388607.0f);
                const int32_t r = static_cast<int32_t>(clampf(buf.right[i], -1.0f, 1.0f) * 8388607.0f);
                rawBytes[i * 6 + 0] = static_cast<uint8_t>(l & 0xFF);
                rawBytes[i * 6 + 1] = static_cast<uint8_t>((l >> 8) & 0xFF);
                rawBytes[i * 6 + 2] = static_cast<uint8_t>((l >> 16) & 0xFF);
                rawBytes[i * 6 + 3] = static_cast<uint8_t>(r & 0xFF);
                rawBytes[i * 6 + 4] = static_cast<uint8_t>((r >> 8) & 0xFF);
                rawBytes[i * 6 + 5] = static_cast<uint8_t>((r >> 16) & 0xFF);
            }
        }
        out.write(reinterpret_cast<const char*>(rawBytes.data()),
                  static_cast<std::streamsize>(chunk * blockAlign));
        written += chunk;
    }

    {
        std::lock_guard<std::mutex> lock(transportMutex_);
        transport_ = savedState;
    }
    return out.good();
}

} // namespace prgt
