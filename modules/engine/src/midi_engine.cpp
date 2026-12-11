#include "prgt/engine/midi_engine.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

namespace {
void CALLBACK WinMmMidiInProc(HMIDIIN, UINT wMsg, DWORD_PTR dwInstance, DWORD_PTR dwParam1, DWORD_PTR) {
    if (wMsg == MIM_DATA && dwInstance != 0) {
        auto* engine = reinterpret_cast<prgt::MidiEngine*>(dwInstance);
        engine->injectRawShortMessage(static_cast<uint32_t>(dwParam1), 0);
    }
}
} // namespace
#endif

namespace prgt {

MidiEngine::MidiEngine() = default;

MidiEngine::~MidiEngine() {
    closeInputDevice();
}

std::vector<MidiDeviceInfo> MidiEngine::enumerateInputDevices() {
    std::vector<MidiDeviceInfo> list;
#ifdef _WIN32
    const UINT count = midiInGetNumDevs();
    for (UINT i = 0; i < count; ++i) {
        MIDIINCAPSA caps{};
        if (midiInGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            list.push_back({static_cast<uint32_t>(i), caps.szPname});
        }
    }
#endif
    return list;
}

bool MidiEngine::openInputDevice(uint32_t deviceId, MidiCallback cb) {
    closeInputDevice();
    callback_ = std::move(cb);
#ifdef _WIN32
    HMIDIIN hIn = nullptr;
    if (midiInOpen(&hIn, deviceId, reinterpret_cast<DWORD_PTR>(&WinMmMidiInProc),
                   reinterpret_cast<DWORD_PTR>(this), CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
        return false;
    }
    if (midiInStart(hIn) != MMSYSERR_NOERROR) {
        midiInClose(hIn);
        return false;
    }
    MIDIINCAPSA caps{};
    midiInGetDevCapsA(deviceId, &caps, sizeof(caps));
    activeDeviceName_ = caps.szPname[0] ? caps.szPname : ("MIDI Input " + std::to_string(deviceId));
    midiInHandle_ = hIn;
    deviceOpen_ = true;
    return true;
#else
    (void)deviceId;
    return false;
#endif
}

void MidiEngine::closeInputDevice() {
#ifdef _WIN32
    if (midiInHandle_) {
        HMIDIIN hIn = static_cast<HMIDIIN>(midiInHandle_);
        midiInStop(hIn);
        midiInReset(hIn);
        midiInClose(hIn);
        midiInHandle_ = nullptr;
    }
#endif
    deviceOpen_ = false;
    activeDeviceName_.clear();
}

void MidiEngine::injectRawShortMessage(uint32_t msg, int activeChannelIndex) {
    const uint8_t status = static_cast<uint8_t>(msg & 0xF0u);
    const uint8_t data1 = static_cast<uint8_t>((msg >> 8) & 0x7Fu);
    const uint8_t data2 = static_cast<uint8_t>((msg >> 16) & 0x7Fu);

    MidiEvent ev;
    ev.channelIndex = activeChannelIndex;
    if (status == 0x90 && data2 > 0) {
        ev.type = MidiType::NoteOn;
        ev.note = data1;
        ev.velocity = static_cast<float>(data2) / 127.0f;
    } else if (status == 0x80 || (status == 0x90 && data2 == 0)) {
        ev.type = MidiType::NoteOff;
        ev.note = data1;
        ev.velocity = 0.0f;
    } else if (status == 0xB0) {
        ev.type = MidiType::ControlChange;
        ev.note = data1; // CC number
        ev.velocity = static_cast<float>(data2) / 127.0f;
    } else if (status == 0xE0) {
        ev.type = MidiType::PitchBend;
        const int bend14 = (static_cast<int>(data2) << 7) | static_cast<int>(data1);
        ev.finePitch = (static_cast<float>(bend14 - 8192) / 8192.0f) * 2.0f; // +/- 2 semitones
    } else {
        return;
    }

    if (callback_) callback_(ev);
}

void MidiEngine::armMidiLearn(int mixerTrack, const std::string& paramName) {
    std::lock_guard<std::mutex> lock(learnMutex_);
    learnArmed_ = true;
    learnTrack_ = mixerTrack;
    learnParam_ = paramName;
}

void MidiEngine::cancelMidiLearn() {
    std::lock_guard<std::mutex> lock(learnMutex_);
    learnArmed_ = false;
}

void MidiEngine::clearBindings() {
    std::lock_guard<std::mutex> lock(learnMutex_);
    bindings_.clear();
}

std::vector<std::tuple<int, std::string, float>> MidiEngine::processCcForLearnAndBindings(int ccNumber, float normalized01) {
    std::lock_guard<std::mutex> lock(learnMutex_);
    const float v = clampf(normalized01, 0.0f, 1.0f);
    if (learnArmed_) {
        // Update existing binding for same CC or add new
        bool updated = false;
        for (auto& b : bindings_) {
            if (b.ccNumber == ccNumber && b.targetMixerTrack == learnTrack_ && b.targetParam == learnParam_) {
                updated = true;
                break;
            }
        }
        if (!updated) {
            bindings_.push_back({ccNumber, learnTrack_, learnParam_, 0.0f, 1.0f});
        }
        learnArmed_ = false;
    }

    std::vector<std::tuple<int, std::string, float>> out;
    for (const auto& b : bindings_) {
        if (b.ccNumber == ccNumber) {
            const float mapped = b.minVal + v * (b.maxVal - b.minVal);
            out.emplace_back(b.targetMixerTrack, b.targetParam, mapped);
        }
    }
    return out;
}

namespace {

void writeBe16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeBe32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeVlq(std::vector<uint8_t>& buf, uint32_t v) {
    uint8_t tmp[5];
    int n = 0;
    tmp[n++] = static_cast<uint8_t>(v & 0x7Fu);
    while ((v >>= 7) > 0) {
        tmp[n++] = static_cast<uint8_t>((v & 0x7Fu) | 0x80u);
    }
    for (int i = n - 1; i >= 0; --i) buf.push_back(tmp[i]);
}

uint32_t readBe32(const std::vector<uint8_t>& d, size_t& pos) {
    if (pos + 4 > d.size()) return 0;
    uint32_t v = (static_cast<uint32_t>(d[pos]) << 24) | (static_cast<uint32_t>(d[pos + 1]) << 16) |
                 (static_cast<uint32_t>(d[pos + 2]) << 8) | static_cast<uint32_t>(d[pos + 3]);
    pos += 4;
    return v;
}

uint16_t readBe16(const std::vector<uint8_t>& d, size_t& pos) {
    if (pos + 2 > d.size()) return 0;
    uint16_t v = static_cast<uint16_t>((d[pos] << 8) | d[pos + 1]);
    pos += 2;
    return v;
}

uint32_t readVlq(const std::vector<uint8_t>& d, size_t& pos) {
    uint32_t v = 0;
    for (int i = 0; i < 4 && pos < d.size(); ++i) {
        const uint8_t b = d[pos++];
        v = (v << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0) break;
    }
    return v;
}

} // namespace

bool MidiEngine::exportMidiFile(const std::string& filePath, const std::vector<SmfNote>& notes, double bpm) {
    struct RawEv {
        uint32_t tick;
        uint8_t status;
        uint8_t d1;
        uint8_t d2;
    };
    const uint16_t division = 480;
    const double scale = static_cast<double>(division) / static_cast<double>(kPpq);

    std::vector<RawEv> evs;
    for (const auto& n : notes) {
        const uint32_t tOn = static_cast<uint32_t>((std::max)(0.0, std::round(n.startTick * scale)));
        const uint32_t tOff = static_cast<uint32_t>((std::max)(static_cast<double>(tOn + 1),
                                                               std::round((n.startTick + n.durationTicks) * scale)));
        const uint8_t p = static_cast<uint8_t>((std::max)(0, (std::min)(127, n.pitch)));
        const uint8_t vel = static_cast<uint8_t>((std::max)(1, (std::min)(127, static_cast<int>(std::round(n.velocity * 127.0f)))));
        evs.push_back({tOn, 0x90, p, vel});
        evs.push_back({tOff, 0x80, p, 0});
    }
    std::stable_sort(evs.begin(), evs.end(), [](const RawEv& a, const RawEv& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        return a.status < b.status; // NoteOff before NoteOn at same tick
    });

    std::vector<uint8_t> track;
    // Tempo meta-event (FF 51 03 tt tt tt)
    const uint32_t usPerBeat = static_cast<uint32_t>(std::round(60000000.0 / (std::max)(20.0, bpm)));
    writeVlq(track, 0);
    track.push_back(0xFF); track.push_back(0x51); track.push_back(0x03);
    track.push_back(static_cast<uint8_t>((usPerBeat >> 16) & 0xFF));
    track.push_back(static_cast<uint8_t>((usPerBeat >> 8) & 0xFF));
    track.push_back(static_cast<uint8_t>(usPerBeat & 0xFF));

    uint32_t lastTick = 0;
    for (const auto& e : evs) {
        writeVlq(track, e.tick - lastTick);
        lastTick = e.tick;
        track.push_back(e.status);
        track.push_back(e.d1);
        track.push_back(e.d2);
    }
    // End of track meta-event
    writeVlq(track, 0);
    track.push_back(0xFF); track.push_back(0x2F); track.push_back(0x00);

    std::vector<uint8_t> file;
    file.insert(file.end(), {'M', 'T', 'h', 'd'});
    writeBe32(file, 6);
    writeBe16(file, 0);        // Format 0
    writeBe16(file, 1);        // 1 track
    writeBe16(file, division); // 480 PPQ

    file.insert(file.end(), {'M', 'T', 'r', 'k'});
    writeBe32(file, static_cast<uint32_t>(track.size()));
    file.insert(file.end(), track.begin(), track.end());

    std::ofstream out(filePath, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    return out.good();
}

bool MidiEngine::importMidiFile(const std::string& filePath, std::vector<SmfNote>& outNotes, double* outBpm) {
    std::ifstream f(filePath, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.size() < 14 || std::string(reinterpret_cast<const char*>(data.data()), 4) != "MThd") {
        return false;
    }

    size_t pos = 4;
    const uint32_t hdrLen = readBe32(data, pos);
    (void)readBe16(data, pos); // format
    const uint16_t numTracks = readBe16(data, pos);
    const uint16_t division = readBe16(data, pos);
    pos = 8 + hdrLen;
    if (division == 0 || (division & 0x8000u)) return false;

    const double tickScale = static_cast<double>(kPpq) / static_cast<double>(division);
    outNotes.clear();

    for (uint16_t tr = 0; tr < numTracks && pos + 8 <= data.size(); ++tr) {
        if (std::string(reinterpret_cast<const char*>(data.data() + pos), 4) != "MTrk") break;
        pos += 4;
        const uint32_t trkLen = readBe32(data, pos);
        const size_t trkEnd = (std::min)(data.size(), pos + trkLen);

        uint32_t absTick = 0;
        uint8_t runningStatus = 0;
        std::map<int, std::pair<double, float>> activeNotes;

        while (pos < trkEnd) {
            absTick += readVlq(data, pos);
            if (pos >= trkEnd) break;

            uint8_t status = data[pos];
            if (status & 0x80u) {
                pos++;
                if (status < 0xF0u) runningStatus = status;
            } else {
                status = runningStatus;
            }

            if (status == 0xFF) {
                if (pos >= trkEnd) break;
                const uint8_t metaType = data[pos++];
                const uint32_t metaLen = readVlq(data, pos);
                if (metaType == 0x51 && metaLen == 3 && pos + 3 <= trkEnd && outBpm) {
                    const uint32_t us = (static_cast<uint32_t>(data[pos]) << 16) |
                                        (static_cast<uint32_t>(data[pos + 1]) << 8) | data[pos + 2];
                    if (us > 0) *outBpm = 60000000.0 / static_cast<double>(us);
                }
                pos = (std::min)(trkEnd, pos + metaLen);
            } else if (status == 0xF0 || status == 0xF7) {
                const uint32_t sysexLen = readVlq(data, pos);
                pos = (std::min)(trkEnd, pos + sysexLen);
            } else {
                const uint8_t type = status & 0xF0u;
                if (type == 0xC0 || type == 0xD0) {
                    if (pos < trkEnd) pos++;
                } else {
                    if (pos + 2 > trkEnd) break;
                    const uint8_t d1 = data[pos++];
                    const uint8_t d2 = data[pos++];
                    const double prgtTick = static_cast<double>(absTick) * tickScale;
                    if (type == 0x90 && d2 > 0) {
                        activeNotes[d1] = {prgtTick, static_cast<float>(d2) / 127.0f};
                    } else if (type == 0x80 || (type == 0x90 && d2 == 0)) {
                        auto it = activeNotes.find(d1);
                        if (it != activeNotes.end()) {
                            outNotes.push_back({
                                it->second.first,
                                (std::max)(60.0, prgtTick - it->second.first),
                                static_cast<int>(d1),
                                it->second.second
                            });
                            activeNotes.erase(it);
                        }
                    }
                }
            }
        }
        pos = trkEnd;
    }

    std::sort(outNotes.begin(), outNotes.end(), [](const SmfNote& a, const SmfNote& b) {
        return a.startTick < b.startTick;
    });
    return true;
}

} // namespace prgt
