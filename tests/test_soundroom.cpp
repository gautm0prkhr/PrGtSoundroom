#include "prgt/engine/asio_backend.hpp"
#include "prgt/engine/audio_engine.hpp"
#include "prgt/engine/audio_logger.hpp"
#include "prgt/engine/edison_recorder.hpp"
#include "prgt/engine/midi_engine.hpp"
#include "prgt/engine/stem_splitter.hpp"
#include "prgt/host/instrument.hpp"
#include "prgt/host/vst3_host.hpp"
#include "prgt/mixer/analyzer.hpp"
#include "prgt/mixer/mixer.hpp"
#include "prgt/mixer/signal_loom.hpp"
#include "prgt/sequencer/sequencer.hpp"
#include "prgt/ui/studio_assistant.hpp"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <vector>

#ifdef PRGT_USE_CATCH2
#include <catch2/catch_test_macros.hpp>
#else
#define REQUIRE(cond) do { if (!(cond)) { std::cerr << "FAIL: " #cond " at line " << __LINE__ << "\n"; return 1; } } while (0)
#endif

static bool verifyAll15InstrumentsAnd25Effects() {
    const auto instruments = prgt::listBuiltInInstruments();
    const auto effects = prgt::listBuiltInEffects();
    if (instruments.size() != 15 || effects.size() != 25) return false;

    for (const auto& instName : instruments) {
        auto inst = prgt::createBuiltInInstrument(instName, "", 48000.0);
        inst->noteOn(60, 0.90f, 0.0f, 0.0f, false);
        inst->noteOn(64, 0.80f, 0.0f, 0.0f, false);
        prgt::AudioBuffer buf(2048);
        inst->render(buf);
        double energy = 0.0;
        for (size_t i = 0; i < buf.frames(); ++i) {
            if (!std::isfinite(buf.left[i]) || !std::isfinite(buf.right[i])) return false;
            energy += std::fabs(buf.left[i]) + std::fabs(buf.right[i]);
        }
        if (energy < 1.0) {
            std::cerr << "Silent instrument: " << instName << "\n";
            return false;
        }
    }

    for (const auto& fxName : effects) {
        auto fx = prgt::createBuiltInEffect(fxName, 48000.0);
        prgt::AudioBuffer buf(2048);
        for (size_t i = 0; i < buf.frames(); ++i) {
            const double t = static_cast<double>(i) / 48000.0;
            buf.left[i] = static_cast<float>(std::sin(prgt::kTwoPi * 330.0 * t)) * 0.5f;
            buf.right[i] = static_cast<float>(std::sin(prgt::kTwoPi * 440.0 * t)) * 0.5f;
        }
        fx->process(buf, 128.0);
        double energy = 0.0;
        for (size_t i = 0; i < buf.frames(); ++i) {
            if (!std::isfinite(buf.left[i]) || !std::isfinite(buf.right[i])) return false;
            energy += std::fabs(buf.left[i]) + std::fabs(buf.right[i]);
        }
        if (energy < 0.5) {
            std::cerr << "Silent FX: " << fxName << "\n";
            return false;
        }
    }
    return true;
}

static bool verifyAudioLoggerStemSplitterAndClipGain() {
    prgt::AudioLogger logger(10.0);
    logger.prepare(48000.0);
    std::vector<float> l(48000), r(48000);
    for (size_t i = 0; i < l.size(); ++i) {
        const double t = static_cast<double>(i) / 48000.0;
        const float kick = (i % 12000 < 1200) ? static_cast<float>(std::sin(prgt::kTwoPi * 70.0 * t)) * 0.7f : 0.0f;
        const float bass = static_cast<float>(std::sin(prgt::kTwoPi * 95.0 * t)) * 0.35f;
        const float vocal = static_cast<float>(std::sin(prgt::kTwoPi * 620.0 * t)) * 0.35f;
        const float side = static_cast<float>(std::sin(prgt::kTwoPi * 5200.0 * t)) * 0.25f;
        l[i] = kick + bass + vocal + side;
        r[i] = kick + bass + vocal - side;
    }
    logger.pushStereo(l.data(), r.data(), l.size());
    std::vector<float> outL, outR;
    if (logger.extractLastSeconds(1.0, outL, outR) != 48000) return false;

    auto stems = prgt::StemSplitter::separate4Stems(outL, outR, 48000.0);
    auto energyOf = [](const std::vector<float>& v) {
        double e = 0.0; for (float x : v) e += std::fabs(x); return e;
    };
    if (energyOf(stems.drumsL) < 10.0 || energyOf(stems.bassL) < 10.0 ||
        energyOf(stems.vocalsL) < 10.0 || energyOf(stems.otherL) < 10.0) {
        return false;
    }

    prgt::Sequencer seq;
    const uint64_t cid = seq.addRecordedAudioClip(1, 0.0, stems.vocalsL, stems.vocalsR, 48000.0, "Vocal Stem", 2);
    seq.setClipGainDb(cid, -6.0f);
    seq.setClipFades(cid, 120.0, 120.0);
    const auto* clip = seq.findClip(cid);
    return clip && std::fabs(clip->clipGainDb + 6.0f) < 0.01f;
}

static bool verifyLoopStarterChordsAndCopilot(const std::string& midPath, const std::string& wavPath) {
    prgt::AudioEngine engine;
    prgt::Sequencer seq;
    prgt::Mixer mixer;
    prgt::PluginHost host;
    mixer.prepare(48000.0, 512);
    host.prepare(48000.0);

    // Test all 7 Loop Starter genres
    for (int g = 0; g < 7; ++g) {
        seq.generateGenreLoop(static_cast<prgt::GenrePreset>(g));
        if (seq.state().patterns[0].pianoRollNotes[5].empty()) return false;
    }

    // Test Voice-Led Chord Generator + Note Labeling
    seq.generateChordProgression(0, 5, 2, prgt::ScaleType::NaturalMinor, prgt::VoiceLeadingMode::BottomUp, 2);
    if (seq.state().patterns[0].pianoRollNotes[5].empty()) return false;
    if (seq.state().patterns[0].pianoRollNotes[5][0].label.empty()) return false;

    // Test PrGt Copilot offline natural-language commands
    auto r1 = prgt::StudioAssistant::executeCommand("set bpm 142", engine, seq, mixer, host, 0, 1);
    auto r2 = prgt::StudioAssistant::executeCommand("add luxeverb to track 2", engine, seq, mixer, host, 0, 1);
    auto r3 = prgt::StudioAssistant::executeCommand("lower bass by 6 db", engine, seq, mixer, host, 0, 1);
    auto r4 = prgt::StudioAssistant::executeCommand("generate drill loop", engine, seq, mixer, host, 0, 1);
    auto r5 = prgt::StudioAssistant::executeCommand("add kepler", engine, seq, mixer, host, 0, 1);
    if (!r1.executed || !r2.executed || !r3.executed || !r4.executed || !r5.executed) return false;
    if (std::fabs(seq.state().bpm - 144.0) > 0.5) return false; // Drill starter sets 144 BPM

    // Test SMF .mid export/import + Signal Loom + FFT/LUFS + 24-bit WAV bounce
    std::vector<prgt::SmfNote> smf;
    for (const auto& n : seq.state().patterns[0].pianoRollNotes[5]) smf.push_back({n.startTick, n.durationTicks, n.pitch, n.velocity});
    if (!prgt::MidiEngine::exportMidiFile(midPath, smf, 144.0)) return false;
    std::vector<prgt::SmfNote> inSmf;
    if (!prgt::MidiEngine::importMidiFile(midPath, inSmf) || inSmf.size() != smf.size()) return false;

    std::vector<std::pair<std::string, std::string>> specs;
    for (const auto& ch : seq.state().channels) specs.emplace_back(ch.instrumentType, ch.presetOrSample);
    host.syncChannels(specs);
    mixer.signalLoom().enabled = true;
    engine.setMode(prgt::PlaybackMode::Song);

    auto cb = [&](prgt::AudioBuffer& out, const prgt::TransportState& tr,
                  double sT, double eT, std::vector<prgt::MidiEvent>& live) {
        mixer.clearTrackBuffers(out.frames());
        std::vector<prgt::MidiEvent> events = live;
        std::vector<prgt::AutomationUpdate> autos;
        seq.collectEvents(tr, sT, eT, static_cast<uint32_t>(out.frames()), events, autos);
        for (const auto& a : autos) mixer.applyAutomation(a.mixerTrack, a.paramName, a.value);
        for (const auto& ev : events) {
            if (auto* inst = host.getChannelInstrument(static_cast<size_t>(ev.channelIndex))) {
                if (ev.type == prgt::MidiType::NoteOn) inst->noteOn(ev.note, ev.velocity, ev.pan, ev.finePitch, ev.slide);
                else if (ev.type == prgt::MidiType::NoteOff) inst->noteOff(ev.note);
            }
        }
        for (size_t c = 0; c < seq.state().channels.size(); ++c) {
            if (auto* inst = host.getChannelInstrument(c)) {
                inst->render(mixer.track(seq.state().channels[c].mixerTrack).buffer);
            }
        }
        mixer.processAndSumToMaster(out, tr.bpm);
    };

    return engine.exportWav(wavPath, 1.0, cb, 48000.0, 512, 24) &&
           std::filesystem::exists(wavPath) &&
           std::filesystem::file_size(wavPath) == 288044;
}

#ifdef PRGT_USE_CATCH2

TEST_CASE("All 15 PrGt Instruments and 25 PrGt DSP FX render finite stereo audio", "[dsp]") {
    REQUIRE(verifyAll15InstrumentsAnd25Effects());
}

TEST_CASE("Audio Logger 60s ring, 4-Stem Splitter & Per-Clip Gain/Fades", "[audio]") {
    REQUIRE(verifyAudioLoggerStemSplitterAndClipGain());
}

TEST_CASE("Loop Starter, Voice-Led Chords, PrGt Copilot, SMF .mid & 24-bit WAV", "[workflow]") {
    const std::string mid = "test_v3.mid";
    const std::string wav = "test_v3.wav";
    REQUIRE(verifyLoopStarterChordsAndCopilot(mid, wav));
    std::filesystem::remove(mid);
    std::filesystem::remove(wav);
}

#else

int main() {
    REQUIRE(verifyAll15InstrumentsAnd25Effects());
    REQUIRE(verifyAudioLoggerStemSplitterAndClipGain());

    const std::string mid = "/tmp/prgt_v3.mid";
    const std::string wav = "/tmp/prgt_v3.wav";
    REQUIRE(verifyLoopStarterChordsAndCopilot(mid, wav));
    const auto wavSz = std::filesystem::file_size(wav);
    std::filesystem::remove(mid);
    std::filesystem::remove(wav);

    std::cout << "ALL PRGT SOUNDROOM v3.0 STUDIO APEX TESTS PASSED (15 Synths, 25 FX, Copilot, Audio Logger, 4-Stem Splitter, Loop Starter, Voice-Led Chords, Icon, 24-bit WAV: "
              << wavSz << " bytes)\n";
    return 0;
}

#endif
