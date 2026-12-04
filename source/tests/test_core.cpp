// File: tests/test_core.cpp
// Purpose: Catch2 unit tests covering v0.1-v0.5 (SPSC FIFO, Transport, ConsoleDeck Sidechain,
//          WAV I/O, PrGt Sampler, .prgt Save/Load, Offline WAV Export, VST3 MemoryBStream,
//          Lock-Free AudioSnapshotStore concurrency, Signal Loom DAG, and Stage AudioClip rendering)
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "prgt/engine/lock_free_queue.hpp"
#include "prgt/engine/transport.hpp"
#include "prgt/engine/wav_io.hpp"
#include "prgt/host/builtin_synths.hpp"
#include "prgt/host/sampler_plugin.hpp"
#include "prgt/host/vst3_abi_minimal.hpp"
#include "prgt/mixer/console_deck.hpp"
#include "prgt/mixer/signal_loom.hpp"
#include "prgt/sequencer/offline_exporter.hpp"
#include "prgt/sequencer/project_serializer.hpp"
#include "prgt/sequencer/project_state.hpp"

#include <atomic>
#include <windows.h>
#include <cmath>
#include <filesystem>
#include <thread>
#include <vector>

TEST_CASE("SpscRingBuffer preserves FIFO order and capacity bounds", "[engine]") {
    prgt::engine::SpscRingBuffer<int, 4> q;
    REQUIRE(q.empty());
    REQUIRE(q.push(10));
    REQUIRE(q.push(20));
    REQUIRE(q.push(30));
    REQUIRE_FALSE(q.push(40));

    int v = 0;
    REQUIRE(q.pop(v)); REQUIRE(v == 10);
    REQUIRE(q.pop(v)); REQUIRE(v == 20);
    REQUIRE(q.pop(v)); REQUIRE(v == 30);
    REQUIRE_FALSE(q.pop(v));
    REQUIRE(q.empty());
}

TEST_CASE("Transport splits audio block accurately across loop wrap", "[engine]") {
    prgt::engine::Transport tr;
    tr.setSampleRate(48000.0);
    tr.setBpm(120.0);
    tr.setLoopEnabled(true);
    tr.setLoopTicks(0.0, 960.0);
    tr.seekTick(956.0);
    tr.setPlaying(true);

    prgt::engine::Transport::BlockSlice slices[2]{};
    const uint32_t count = tr.advanceBlock(256, slices);

    REQUIRE(count == 2);
    REQUIRE(slices[0].numFrames == 100);
    REQUIRE(slices[0].bufferOffset == 0);
    REQUIRE(slices[1].numFrames == 156);
    REQUIRE(slices[1].bufferOffset == 100);
    REQUIRE(slices[1].startSample == 0);
    REQUIRE(tr.currentSample() == 156);
}

TEST_CASE("ConsoleDeck prevents routing cycles and ducks audio via Sidechain Key Feed", "[mixer]") {
    prgt::mixer::ConsoleDeck deck;
    deck.prepare(48000.0);

    REQUIRE(deck.addRoute(prgt::mixer::RouteEdge{ 1, 2, 1.0f, false, true }));
    REQUIRE(deck.wouldCreateCycle(2, 1));
    REQUIRE_FALSE(deck.addRoute(prgt::mixer::RouteEdge{ 2, 1, 1.0f, false, false }));

    prgt::mixer::SidechainCompParams sc{};
    sc.enabled        = true;
    sc.useExternalKey = true;
    sc.thresholdDb    = -24.0f;
    sc.ratio          = 8.0f;
    sc.attackMs       = 1.0f;
    sc.releaseMs      = 50.0f;
    deck.strip(2).comp.setParams(sc);

    deck.removeRoute(1, 0, false);
    deck.addRoute(prgt::mixer::RouteEdge{ 1, 2, 1.0f, true, true });

    prgt::engine::StereoBuffer keyBuf{}, padBuf{}, masterOut{};
    for (uint32_t i = 0; i < 512; ++i) {
        keyBuf.left[i] = keyBuf.right[i] = 0.8f;
        padBuf.left[i] = padBuf.right[i] = 0.5f;
    }

    deck.beginBlock(512);
    deck.feedStrip(1, keyBuf, 512);
    deck.feedStrip(2, padBuf, 512);
    deck.processGraph(masterOut, 512);

    REQUIRE(deck.strip(2).comp.gainReductionDb() > 6.0f);
    REQUIRE(std::fabs(masterOut.left[511]) < 0.25f);
}

TEST_CASE("v0.2 WAV roundtrip and PrGtSampler polyphonic playback", "[v0.2]") {
    const auto tmpWav = std::filesystem::temp_directory_path() / "prgt_test_sine.wav";
    std::vector<float> l(4800), r(4800);
    for (std::size_t i = 0; i < l.size(); ++i) {
        const float s = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        l[i] = s;
        r[i] = -s;
    }

    std::string err;
    REQUIRE(prgt::engine::saveWavFile(tmpWav, l, r, 48000.0, false, err));

    prgt::engine::WavAudioData loaded{};
    REQUIRE(prgt::engine::loadWavFile(tmpWav, loaded, err));
    REQUIRE(loaded.frameCount() == 4800);
    REQUIRE(loaded.sampleRate == Catch::Approx(48000.0));
    REQUIRE(loaded.left[100] == Catch::Approx(l[100]).margin(0.001f));

    prgt::host::PrGtSamplerPlugin sampler;
    sampler.prepare(48000.0, 256);
    REQUIRE(sampler.loadSampleFromFile(tmpWav, err));

    prgt::engine::MidiBlock midi{};
    midi.push(prgt::engine::MidiEvent::makeNoteOn(0, 0, 60, 127));
    prgt::engine::StereoBuffer out{};
    sampler.process(out, midi, 256);

    float pL = 0.0f, pR = 0.0f;
    out.computePeaks(256, pL, pR);
    REQUIRE(pL > 0.1f);
    REQUIRE(pR > 0.1f);

    std::filesystem::remove(tmpWav);
}

TEST_CASE("v0.2 .prgt JSON project save/load and offline WAV master export", "[v0.2]") {
    prgt::sequencer::ProjectState proj;
    proj.prepareAudio(48000.0);
    proj.transport().setBpm(134.5);
    proj.togglePulseStepUndoable(0, 0, 1, 118);

    const auto tmpPrgt = std::filesystem::temp_directory_path() / "prgt_test_proj.prgt";
    const auto tmpWav  = std::filesystem::temp_directory_path() / "prgt_test_master.wav";
    std::string err;

    REQUIRE(prgt::sequencer::PrgtProjectSerializer::saveToFile(proj, tmpPrgt, err));

    prgt::sequencer::ProjectState loaded;
    REQUIRE(prgt::sequencer::PrgtProjectSerializer::loadFromFile(loaded, tmpPrgt, err));
    REQUIRE(loaded.transport().bpm() == Catch::Approx(134.5));
    REQUIRE(loaded.motifs()[0].pulseRows[0].stepVelocities[1] == 118);

    REQUIRE(prgt::sequencer::OfflineWavExporter::exportMasterWav(loaded, tmpWav, 1.0, 48000.0, false, err));
    prgt::engine::WavAudioData exported{};
    REQUIRE(prgt::engine::loadWavFile(tmpWav, exported, err));
    REQUIRE(exported.frameCount() > 40000);

    std::filesystem::remove(tmpPrgt);
    std::filesystem::remove(tmpWav);
}

TEST_CASE("v0.3 VST3 MemoryBStream supports read/write/seek/tell", "[v0.3]") {
    prgt::host::vst3::MemoryBStream stream;
    const uint32_t magic = 0x50524754u;
    int32_t written = 0;
    REQUIRE(stream.write(const_cast<uint32_t*>(&magic), 4, &written) == prgt::host::vst3::kResultOk);
    REQUIRE(written == 4);

    stream.rewind();
    uint32_t readBack = 0;
    int32_t nRead = 0;
    REQUIRE(stream.read(&readBack, 4, &nRead) == prgt::host::vst3::kResultOk);
    REQUIRE(nRead == 4);
    REQUIRE(readBack == magic);
}

TEST_CASE("v0.4 Lock-Free AudioSnapshotStore handles concurrent UI publishes and Audio renders", "[v0.4]") {
    prgt::sequencer::ProjectState proj;
    proj.prepareAudio(48000.0);
    proj.transport().setPlaying(true);

    std::atomic<bool> stop{false};
    std::atomic<uint64_t> renderedBlocks{0};

    std::thread audioThread([&]() {
        prgt::engine::StereoBuffer out{};
        while (!stop.load(std::memory_order_relaxed)) {
            proj.renderAudioBlock(out, 128, 48000.0);
            renderedBlocks.fetch_add(1, std::memory_order_relaxed);
        }
    });

    for (int i = 0; i < 60; ++i) {
        proj.togglePulseStepUndoable(0, 0, static_cast<uint32_t>(i % 16), 110);
        std::this_thread::yield();
    }
    while (renderedBlocks.load(std::memory_order_relaxed) < 10) {
        std::this_thread::yield();
    }

    stop.store(true, std::memory_order_relaxed);
    audioThread.join();

    REQUIRE(renderedBlocks.load() > 0);
    REQUIRE(proj.snapshotStore().currentVersion() >= 60);
}

TEST_CASE("v0.5 SignalLoom prevents cycles and processes parallel audio paths", "[v0.5]") {
    prgt::mixer::SignalLoomEffect loom;
    loom.prepare(48000.0);

    // Output -> Input must be rejected as cycle
    REQUIRE(loom.wouldCreateCycle(prgt::mixer::SignalLoomEffect::kOutputNodeId,
                                  prgt::mixer::SignalLoomEffect::kInputNodeId));
    REQUIRE_FALSE(loom.connect(prgt::mixer::SignalLoomEffect::kOutputNodeId,
                               prgt::mixer::SignalLoomEffect::kInputNodeId, 1.0f));

    prgt::engine::StereoBuffer buf{};
    for (uint32_t i = 0; i < 256; ++i) {
        buf.left[i] = buf.right[i] = 0.4f * std::sin(0.1f * static_cast<float>(i));
    }
    loom.process(buf, 256);

    float pL = 0.0f, pR = 0.0f;
    buf.computePeaks(256, pL, pR);
    REQUIRE(pL > 0.1f);
    REQUIRE(pR > 0.1f);
}

TEST_CASE("v0.5 StageTimeline renders AudioClip assets in Stage mode", "[v0.5]") {
    prgt::sequencer::ProjectState proj;
    proj.prepareAudio(48000.0);

    auto wav = std::make_shared<prgt::engine::WavAudioData>();
    wav->sampleRate = 48000.0;
    wav->left.assign(4096, 0.5f);
    wav->right.assign(4096, 0.5f);

    // Mute instruments so only AudioClip contributes energy
    {
        std::lock_guard<std::mutex> lock(proj.mutex());
        for (auto& inst : proj.instruments()) inst.muted = true;
    }
    proj.addAudioClipAsset("Test Vocal", "", wav, true, 2, 0.0);
    proj.setPlaybackMode(prgt::sequencer::PlaybackMode::Stage);
    proj.transport().seekTick(0.0);
    proj.transport().setPlaying(true);

    prgt::engine::StereoBuffer out{};
    proj.renderAudioBlock(out, 256, 48000.0);
    float pL = 0.0f, pR = 0.0f;
    out.computePeaks(256, pL, pR);
    REQUIRE(pL > 0.15f);
    REQUIRE(pR > 0.15f);
}

TEST_CASE("Offline export restores the playback session after success and write failure", "[export]") {
    auto project = std::make_unique<prgt::sequencer::ProjectState>();
    project->prepareAudio(44100.0);
    project->transport().seekTick(240.0);
    const auto originalSample = project->transport().currentSample();
    project->transport().setPlaying(true);
    project->instruments()[1].solo = true;
    project->publishAudioSnapshot();

    const auto root = std::filesystem::temp_directory_path() /
        ("prgt_export_" + std::to_string(GetCurrentProcessId()));
    REQUIRE(std::filesystem::create_directory(root));
    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(dir, error); }
    } cleanup{root};

    using prgt::sequencer::OfflineWavExporter;
    std::string error;
    SECTION("Master WAV uses the export rate") {
        const auto output = root / "master.wav";
        REQUIRE(OfflineWavExporter::exportMasterWav(*project, output, 1, 48000, true, error));
        prgt::engine::WavAudioData wav;
        REQUIRE(prgt::engine::loadWavFile(output, wav, error));
        REQUIRE(wav.sampleRate == 48000.0);
    }
    SECTION("All five default stems are written") {
        REQUIRE(OfflineWavExporter::exportAllStems(*project, root, 1, 48000, false, error));
        for (size_t i = 0; i < project->instruments().size(); ++i) {
            const auto name = "stem_" + std::to_string(i + 1) + "_" + project->instruments()[i].name + ".wav";
            REQUIRE(std::filesystem::is_regular_file(root / name));
        }
    }
    SECTION("A blocked stem returns an error") {
        REQUIRE(std::filesystem::create_directory(root / "stem_1_Kick.wav"));
        REQUIRE_FALSE(OfflineWavExporter::exportAllStems(*project, root, 1, 48000, false, error));
        REQUIRE_FALSE(error.empty());
    }
    for (size_t i = 0; i < project->instruments().size(); ++i)
        REQUIRE(project->instruments()[i].solo == (i == 1));
    REQUIRE(project->transport().sampleRate() == 44100);
    REQUIRE(project->transport().currentSample() == originalSample);
    REQUIRE(project->transport().isPlaying());
}

TEST_CASE("Stage recordings and instrument solo survive project reopen", "[project]") {
    using namespace prgt::sequencer;
    auto project = std::make_unique<ProjectState>();
    auto audio = std::make_shared<prgt::engine::WavAudioData>();
    audio->sampleRate = 44100;
    audio->left = {0.125f, -0.375f};
    audio->right = {-0.75f, 0.25f};
    project->instruments()[1].solo = true;
    project->addAudioClipAsset("Vocal take", "", audio);
    const auto file = std::filesystem::temp_directory_path() /
        ("prgt_take_" + std::to_string(GetCurrentProcessId()) + ".prgt");
    struct Cleanup {
        std::filesystem::path file;
        ~Cleanup() { std::error_code ec; std::filesystem::remove(file, ec); }
    } cleanup{file};
    std::string error;
    REQUIRE(PrgtProjectSerializer::saveToFile(*project, file, error));
    auto reopened = std::make_unique<ProjectState>();
    REQUIRE(PrgtProjectSerializer::loadFromFile(*reopened, file, error));
    REQUIRE(reopened->audioClips().size() == 1);
    const auto& take = reopened->audioClips().front();
    REQUIRE(take.audio);
    REQUIRE(take.audio->sampleRate == 44100);
    REQUIRE(take.audio->left == audio->left);
    REQUIRE(take.audio->right == audio->right);
    REQUIRE(take.name == "Vocal take");
    REQUIRE(take.id == project->audioClips().front().id);
    REQUIRE(reopened->instruments()[1].solo);
    SECTION("Invalid embedded audio leaves the open take intact") {
        std::ofstream(file) << R"({"format":"PrGtSoundroomProject","audioAssets":[{"rate":44100,"left":"!","right":""}]})";
        REQUIRE_FALSE(PrgtProjectSerializer::loadFromFile(*reopened, file, error));
        REQUIRE_FALSE(error.empty());
        REQUIRE(reopened->audioClips().front().audio->left == audio->left);
    }
    SECTION("Opening a legacy project clears the preceding session's audio") {
        // Older saves predate the embedded audioAssets member.
        std::ifstream input(file);
        std::string legacy((std::istreambuf_iterator<char>(input)), {});
        input.close();
        legacy.replace(legacy.find("\"audioAssets\""), 13, "\"unusedAssets\"");
        std::ofstream(file) << legacy;
        REQUIRE(PrgtProjectSerializer::loadFromFile(*reopened, file, error));
        REQUIRE(reopened->audioClips().empty());
    }
}

TEST_CASE("Undo and redo retain edits beyond the old 200-command boundary", "[history]") {
    prgt::sequencer::ProjectState project;
    const auto& step = project.motifs()[0].pulseRows[0].stepVelocities[1];
    const auto original = step;
    for (int i = 0; i < 201; ++i) project.togglePulseStepUndoable(0, 0, 1, 118);
    const auto edited = step;
    REQUIRE(edited != original);
    for (int i = 0; i < 201; ++i) REQUIRE(project.history().undo());
    REQUIRE(step == original);
    REQUIRE_FALSE(project.history().undo());
    for (int i = 0; i < 201; ++i) REQUIRE(project.history().redo());
    REQUIRE(step == edited);
    REQUIRE_FALSE(project.history().redo());
}
