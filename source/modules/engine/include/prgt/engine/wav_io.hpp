// File: modules/engine/include/prgt/engine/wav_io.hpp
// Purpose: Clean-room RIFF/WAVE (.wav) loader (PCM16/PCM24/IEEE_FLOAT32) and exporter (PCM16/FLOAT32)
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace prgt::engine {

struct WavAudioData {
    double             sampleRate = 48000.0;
    std::vector<float> left;
    std::vector<float> right;

    [[nodiscard]] std::size_t frameCount() const noexcept {
        return std::min(left.size(), right.size());
    }

    [[nodiscard]] bool empty() const noexcept {
        return frameCount() == 0;
    }
};

namespace detail {

inline uint16_t readU16LE(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readU32LE(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void writeU16LE(std::ofstream& os, uint16_t v) {
    uint8_t b[2] = { static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu) };
    os.write(reinterpret_cast<const char*>(b), 2);
}

inline void writeU32LE(std::ofstream& os, uint32_t v) {
    uint8_t b[4] = {
        static_cast<uint8_t>(v & 0xFFu),
        static_cast<uint8_t>((v >> 8) & 0xFFu),
        static_cast<uint8_t>((v >> 16) & 0xFFu),
        static_cast<uint8_t>((v >> 24) & 0xFFu)
    };
    os.write(reinterpret_cast<const char*>(b), 4);
}

} // namespace detail

inline bool loadWavFile(const std::filesystem::path& path, WavAudioData& outData, std::string& outError) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        outError = "Failed to open WAV file: " + path.string();
        return false;
    }

    const std::streamsize fileSize = file.tellg();
    if (fileSize < 44) {
        outError = "WAV file too small to contain RIFF header.";
        return false;
    }

    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), fileSize)) {
        outError = "Failed to read WAV file bytes.";
        return false;
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        outError = "Not a valid RIFF/WAVE file.";
        return false;
    }

    bool hasFmt = false;
    bool hasData = false;
    uint16_t audioFormat = 0;
    uint16_t numChannels = 0;
    uint32_t sampleRate  = 0;
    uint16_t bitsPerSample = 0;
    std::size_t dataOffset = 0;
    uint32_t dataSize = 0;

    std::size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t chunkSize = detail::readU32LE(hdr + 4);
        const std::size_t payload = pos + 8;
        if (payload + chunkSize > bytes.size()) {
            break;
        }

        if (std::memcmp(hdr, "fmt ", 4) == 0 && chunkSize >= 16) {
            audioFormat   = detail::readU16LE(bytes.data() + payload + 0);
            numChannels   = detail::readU16LE(bytes.data() + payload + 2);
            sampleRate    = detail::readU32LE(bytes.data() + payload + 4);
            bitsPerSample = detail::readU16LE(bytes.data() + payload + 14);
            // Handle WAVE_FORMAT_EXTENSIBLE (0xFFFE) subformat tag
            if (audioFormat == 0xFFFE && chunkSize >= 40) {
                audioFormat = detail::readU16LE(bytes.data() + payload + 24);
            }
            hasFmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            dataOffset = payload;
            dataSize   = chunkSize;
            hasData = true;
        }

        pos = payload + chunkSize + (chunkSize & 1u); // RIFF word alignment
    }

    if (!hasFmt || !hasData || numChannels == 0 || sampleRate == 0) {
        outError = "WAV file missing valid fmt or data chunk.";
        return false;
    }

    const uint32_t bytesPerSample = bitsPerSample / 8;
    const uint32_t frameStride = bytesPerSample * numChannels;
    if (bytesPerSample == 0 || frameStride == 0) {
        outError = "Unsupported WAV bit depth.";
        return false;
    }

    const std::size_t numFrames = dataSize / frameStride;
    outData.sampleRate = static_cast<double>(sampleRate);
    outData.left.assign(numFrames, 0.0f);
    outData.right.assign(numFrames, 0.0f);

    auto decodeSample = [&](const uint8_t* ptr) -> float {
        if (audioFormat == 1 && bitsPerSample == 16) {
            const int16_t s = static_cast<int16_t>(detail::readU16LE(ptr));
            return static_cast<float>(s) / 32768.0f;
        }
        if (audioFormat == 1 && bitsPerSample == 24) {
            int32_t s = static_cast<int32_t>(ptr[0]) |
                        (static_cast<int32_t>(ptr[1]) << 8) |
                        (static_cast<int32_t>(ptr[2]) << 16);
            if (s & 0x00800000) s |= ~0x00FFFFFF; // Sign extend 24-bit
            return static_cast<float>(s) / 8388608.0f;
        }
        if (audioFormat == 3 && bitsPerSample == 32) {
            float f = 0.0f;
            std::memcpy(&f, ptr, sizeof(float));
            return f;
        }
        return 0.0f;
    };

    if (!((audioFormat == 1 && (bitsPerSample == 16 || bitsPerSample == 24)) ||
          (audioFormat == 3 && bitsPerSample == 32))) {
        outError = "Unsupported WAV encoding (supported: PCM 16/24-bit, IEEE Float 32-bit).";
        return false;
    }

    const uint8_t* src = bytes.data() + dataOffset;
    for (std::size_t f = 0; f < numFrames; ++f) {
        const uint8_t* framePtr = src + f * frameStride;
        const float ch0 = decodeSample(framePtr);
        const float ch1 = (numChannels > 1) ? decodeSample(framePtr + bytesPerSample) : ch0;
        outData.left[f]  = ch0;
        outData.right[f] = ch1;
    }

    return true;
}

inline bool saveWavFile(const std::filesystem::path& path,
                        const std::vector<float>& left,
                        const std::vector<float>& right,
                        double sampleRate,
                        bool float32,
                        std::string& outError) {
    const std::size_t numFrames = std::min(left.size(), right.size());
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    if (!os.is_open()) {
        outError = "Failed to create WAV file: " + path.string();
        return false;
    }

    const uint16_t audioFormat   = float32 ? 3 : 1;
    const uint16_t numChannels   = 2;
    const uint32_t sr            = static_cast<uint32_t>(std::max(8000.0, sampleRate));
    const uint16_t bitsPerSample = float32 ? 32 : 16;
    const uint16_t blockAlign    = static_cast<uint16_t>(numChannels * (bitsPerSample / 8));
    const uint32_t byteRate      = sr * blockAlign;
    const uint32_t dataSize      = static_cast<uint32_t>(numFrames * blockAlign);
    const uint32_t riffSize      = 36 + dataSize;

    os.write("RIFF", 4);
    detail::writeU32LE(os, riffSize);
    os.write("WAVE", 4);

    os.write("fmt ", 4);
    detail::writeU32LE(os, 16);
    detail::writeU16LE(os, audioFormat);
    detail::writeU16LE(os, numChannels);
    detail::writeU32LE(os, sr);
    detail::writeU32LE(os, byteRate);
    detail::writeU16LE(os, blockAlign);
    detail::writeU16LE(os, bitsPerSample);

    os.write("data", 4);
    detail::writeU32LE(os, dataSize);

    if (float32) {
        for (std::size_t i = 0; i < numFrames; ++i) {
            const float l = std::clamp(left[i], -1.0f, 1.0f);
            const float r = std::clamp(right[i], -1.0f, 1.0f);
            os.write(reinterpret_cast<const char*>(&l), sizeof(float));
            os.write(reinterpret_cast<const char*>(&r), sizeof(float));
        }
    } else {
        for (std::size_t i = 0; i < numFrames; ++i) {
            const float l = std::clamp(left[i], -1.0f, 1.0f);
            const float r = std::clamp(right[i], -1.0f, 1.0f);
            const int16_t sL = static_cast<int16_t>(std::lround(l * 32767.0f));
            const int16_t sR = static_cast<int16_t>(std::lround(r * 32767.0f));
            detail::writeU16LE(os, static_cast<uint16_t>(sL));
            detail::writeU16LE(os, static_cast<uint16_t>(sR));
        }
    }

    if (!os.good()) {
        outError = "I/O error while writing WAV file.";
        return false;
    }
    return true;
}

} // namespace prgt::engine
