// File: modules/sequencer/include/prgt/sequencer/offline_exporter.hpp
// Purpose: v0.2 Offline deterministic WAV Master and per-instrument Stem exporter
#pragma once

#include "prgt/engine/wav_io.hpp"
#include "prgt/sequencer/project_state.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace prgt::sequencer {

class OfflineWavExporter {
public:
    static bool exportMasterWav(ProjectState& project,
                                const std::filesystem::path& outputWavPath,
                                double durationBars,
                                double sampleRate,
                                bool float32,
                                std::string& outError) {
        const double sr = std::max(8000.0, sampleRate);
        const bool wasPlaying = project.transport().isPlaying();
        const double savedTick = project.transport().currentTick();

        project.transport().setPlaying(false);
        project.prepareAudio(sr);
        project.transport().seekTick(0.0);
        project.transport().setPlaying(true);

        const double totalTicks = std::max(1.0, durationBars) * engine::Transport::kPpq * 4.0;
        const std::size_t totalFrames = static_cast<std::size_t>(std::llround(totalTicks * project.transport().samplesPerTick()));

        std::vector<float> left;
        std::vector<float> right;
        left.reserve(totalFrames);
        right.reserve(totalFrames);

        engine::StereoBuffer block{};
        constexpr uint32_t kChunk = 256;
        std::size_t rendered = 0;

        while (rendered < totalFrames) {
            const uint32_t n = static_cast<uint32_t>(std::min<std::size_t>(kChunk, totalFrames - rendered));
            project.renderAudioBlock(block, n, sr);
            left.insert(left.end(), block.left.begin(), block.left.begin() + n);
            right.insert(right.end(), block.right.begin(), block.right.begin() + n);
            rendered += n;
        }

        project.transport().setPlaying(wasPlaying);
        project.transport().seekTick(savedTick);

        return engine::saveWavFile(outputWavPath, left, right, sr, float32, outError);
    }

    static bool exportAllStems(ProjectState& project,
                               const std::filesystem::path& outputDirectory,
                               double durationBars,
                               double sampleRate,
                               bool float32,
                               std::string& outError) {
        std::error_code ec;
        std::filesystem::create_directories(outputDirectory, ec);

        std::vector<bool> savedSolo;
        std::size_t instCount = 0;
        {
            std::lock_guard<std::mutex> lock(project.mutex());
            instCount = project.instruments().size();
            savedSolo.reserve(instCount);
            for (const auto& inst : project.instruments()) {
                savedSolo.push_back(inst.solo);
            }
        }

        for (std::size_t i = 0; i < instCount; ++i) {
            std::string safeName;
            {
                std::lock_guard<std::mutex> lock(project.mutex());
                for (std::size_t j = 0; j < instCount; ++j) {
                    project.instruments()[j].solo = (j == i);
                }
                safeName = project.instruments()[i].name;
                for (char& ch : safeName) {
                    if (!std::isalnum(static_cast<unsigned char>(ch))) ch = '_';
                }
            }
            project.publishAudioSnapshot();

            const auto stemPath = outputDirectory / ("stem_" + std::to_string(i + 1) + "_" + safeName + ".wav");
            if (!exportMasterWav(project, stemPath, durationBars, sampleRate, float32, outError)) {
                // Restore solo state before returning
                std::lock_guard<std::mutex> lock(project.mutex());
                for (std::size_t j = 0; j < instCount; ++j) project.instruments()[j].solo = savedSolo[j];
                project.publishAudioSnapshot();
                return false;
            }
        }

        {
            std::lock_guard<std::mutex> lock(project.mutex());
            for (std::size_t j = 0; j < instCount; ++j) project.instruments()[j].solo = savedSolo[j];
        }
        project.publishAudioSnapshot();
        return true;
    }
};

} // namespace prgt::sequencer
