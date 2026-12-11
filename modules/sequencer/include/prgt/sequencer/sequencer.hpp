#pragma once

#include "prgt/engine/types.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace prgt {


enum class ScaleType : uint8_t {
    Chromatic = 0,
    Major = 1,
    NaturalMinor = 2,
    HarmonicMinor = 3,
    Dorian = 4,
    Phrygian = 5,
    MinorPentatonic = 6
};


enum class GenrePreset : uint8_t {
    Trap = 0,
    Drill = 1,
    LoFi = 2,
    House = 3,
    HipHop = 4,
    Synthwave = 5,
    DrumAndBass = 6
};

enum class VoiceLeadingMode : uint8_t {
    Standard = 0,
    TopDown = 1,
    BottomUp = 2
};

enum class ArpDirection : uint8_t {
    Up = 0,
    Down = 1,
    UpDown = 2,
    Random = 3
};

struct StepCell {
    bool active = false;
    float velocity = 0.85f;
    float pan = 0.0f;
    int pitchOffset = 0;
    float shift = 0.0f;
    bool cyanAccent = false;
};

struct NoteEvent {
    uint64_t id = 0;
    double startTick = 0.0;
    double durationTicks = 240.0;
    int pitch = 60;
    float velocity = 0.85f;
    float pan = 0.0f;
    float finePitch = 0.0f;
    bool slide = false;
    bool selected = false;
    std::string label;
};

struct ChannelRackItem {
    std::string name;
    std::string instrumentType;
    std::string presetOrSample;
    int mixerTrack = 1;
    float volume = 0.85f;
    float pan = 0.0f;
    bool muted = false;
    bool solo = false;
    bool defaultCyanPads = false;
    uint32_t colorRgba = 0xFFF5A623;
    int baseNote = 60;
};

struct Pattern {
    std::string name;
    int stepCount = 16;
    std::vector<std::vector<StepCell>> steps;
    std::vector<std::vector<NoteEvent>> pianoRollNotes;

    double lengthTicks() const {
        return static_cast<double>(stepCount) * (static_cast<double>(kPpq) / 4.0);
    }
};

enum class ClipType : uint8_t {
    MotifClip = 0,
    AudioWaveform = 1,
    MidiClip = 2,
    AutomationClip = 3
};

struct AutomationPoint {
    double tickOffset = 0.0; // relative to clip start
    float value = 0.5f;      // 0..1
    float tension = 0.0f;    // -1..+1 curve bend toward next point
};

struct PlaylistClip {
    uint64_t id = 0;
    ClipType type = ClipType::MotifClip;
    int trackIndex = 0;
    int patternIndex = 0;
    double startTick = 0.0;
    double lengthTicks = static_cast<double>(kPpq) * 4.0;
    double sourceOffsetTicks = 0.0; // non-zero after slicing
    std::string label;
    uint32_t colorRgba = 0xFFE86A42;

    int targetMixerTrack = 0;
    std::string targetParam = "Cutoff";
    std::vector<AutomationPoint> automationPoints;
    std::vector<float> waveformPreview;

    // Optional real stereo PCM payload (e.g., recorded in PrGt Edison or imported WAV)
    std::vector<float> audioL;
    std::vector<float> audioR;
    double audioSampleRate = 48000.0;
    int audioMixerTrack = 1;
    float clipGainDb = 0.0f;
    double fadeInTicks = 0.0;
    double fadeOutTicks = 0.0;
};

struct PlaylistTrack {
    std::string name;
    bool muted = false;
    bool solo = false;
    bool armed = false;
    uint32_t accentRgba = 0xFFE86A42;
};

struct ProjectSnapshot {
    std::string projectName = "PrGt Soundroom Session";
    double bpm = 128.0;
    float swing = 0.0f;
    std::vector<ChannelRackItem> channels;
    std::vector<Pattern> patterns;
    std::vector<PlaylistTrack> playlistTracks;
    std::vector<PlaylistClip> playlistClips;
};

struct AutomationUpdate {
    int mixerTrack = 0;
    std::string paramName;
    float value = 0.5f;
};

class Sequencer {
public:
    Sequencer();

    void loadDemoProject();
    void clearProject();

    int addChannel(const std::string& name,
                   const std::string& instrumentType,
                   const std::string& presetOrSample,
                   int mixerTrack,
                   bool defaultCyanPads = false,
                   uint32_t colorRgba = 0xFFF5A623);
    void removeChannel(int channelIndex);
    void toggleStep(int patternIndex, int channelIndex, int stepIndex);
    void setStepVelocity(int patternIndex, int channelIndex, int stepIndex, float velocity);
    void setPatternStepCount(int patternIndex, int newStepCount);
    int addPattern(const std::string& name);

    uint64_t addNote(int patternIndex, int channelIndex, double startTick, double durationTicks,
                     int pitch, float velocity = 0.85f, bool slide = false);
    bool removeNote(int patternIndex, int channelIndex, uint64_t noteId);
    void quantizeNotes(int patternIndex, int channelIndex, double gridTicks);
    void transposeNotes(int patternIndex, int channelIndex, int semitones);
    void stampChord(int patternIndex, int channelIndex, double startTick, double durationTicks,
                    int rootPitch, const std::vector<int>& intervals, float velocity = 0.82f);
    static bool isPitchInScale(int pitch, int rootKey, ScaleType scale);
    void snapNotesToScale(int patternIndex, int channelIndex, int rootKey, ScaleType scale);
    void arpeggiateNotes(int patternIndex, int channelIndex, ArpDirection dir,
                         double stepTicks = 120.0, int octaveSpan = 1, float gate = 0.85f);
    void strumNotes(int patternIndex, int channelIndex, double spreadTicks = 35.0, float velSlope = -0.05f);
    void humanizeNotes(int patternIndex, int channelIndex, double timingTicks = 18.0, float velJitter = 0.12f);
    void generateRiff(int patternIndex, int channelIndex, int rootKey, ScaleType scale, uint32_t seed = 42);
    void recordLiveNote(int patternIndex, int channelIndex, double tick, int pitch, float velocity, double quantizeGrid = 240.0);
    void labelNote(int patternIndex, int channelIndex, uint64_t noteId, const std::string& label);
    void setClipGainDb(uint64_t clipId, float gainDb);
    void setClipFades(uint64_t clipId, double fadeInTicks, double fadeOutTicks);
    void generateChordProgression(int patternIndex, int channelIndex, int rootKey, ScaleType scale,
                                  VoiceLeadingMode voicing = VoiceLeadingMode::TopDown, uint32_t seed = 1);
    void generateGenreLoop(GenrePreset genre);

    // Playlist clip creation & interactive editing
    uint64_t addPlaylistClip(ClipType type, int trackIndex, int patternIndex,
                             double startTick, double lengthTicks, const std::string& customLabel = "");
    uint64_t addRecordedAudioClip(int trackIndex, double startTick,
                                  const std::vector<float>& left, const std::vector<float>& right,
                                  double sampleRate, const std::string& label = "Edison Capture",
                                  int mixerTrack = 1);
    uint64_t addAutomationClip(int trackIndex, int targetMixerTrack, const std::string& paramName,
                               double startTick, double lengthTicks,
                               const std::vector<AutomationPoint>& customPoints = {});
    bool removePlaylistClip(uint64_t clipId);
    bool movePlaylistClip(uint64_t clipId, int newTrackIndex, double newStartTick);
    bool resizePlaylistClip(uint64_t clipId, double newLengthTicks);
    uint64_t slicePlaylistClip(uint64_t clipId, double sliceTick);

    // Interactive Automation node editing
    int addAutomationPoint(uint64_t clipId, double tickOffset, float value, float tension = 0.0f);
    bool moveAutomationPoint(uint64_t clipId, size_t pointIdx, double tickOffset, float value);
    bool setAutomationTension(uint64_t clipId, size_t pointIdx, float tension);
    bool removeAutomationPoint(uint64_t clipId, size_t pointIdx);
    float evaluateAutomation(const PlaylistClip& clip, double localTick) const;

    PlaylistClip* findClip(uint64_t clipId);
    double songLengthTicks() const;

    void pushUndoState();
    bool undo();
    bool redo();
    bool canUndo() const { return !undoStack_.empty(); }
    bool canRedo() const { return !redoStack_.empty(); }

    void collectEvents(const TransportState& transport,
                       double startTick,
                       double endTick,
                       uint32_t blockFrames,
                       std::vector<MidiEvent>& outMidi,
                       std::vector<AutomationUpdate>& outAutomation) const;

    // Mixes real recorded AudioWaveform clips directly into target mixer track buffers
    void renderAudioClips(const TransportState& transport,
                          double startTick,
                          double endTick,
                          uint32_t blockFrames,
                          std::vector<std::pair<int, AudioBuffer>>& outTrackAudio) const;

    bool saveProject(const std::string& filePath) const;
    bool loadProject(const std::string& filePath);

    ProjectSnapshot& state() { return state_; }
    const ProjectSnapshot& state() const { return state_; }

private:
    void ensurePatternChannelSync();
    void collectPatternEvents(int patternIndex,
                              double windowStart,
                              double windowEnd,
                              double blockOriginTick,
                              double ticksPerFrame,
                              float swing,
                              uint32_t blockFrames,
                              std::vector<MidiEvent>& outMidi) const;

    ProjectSnapshot state_;
    std::vector<ProjectSnapshot> undoStack_;
    std::vector<ProjectSnapshot> redoStack_;
    uint64_t nextId_ = 1;
};

} // namespace prgt
