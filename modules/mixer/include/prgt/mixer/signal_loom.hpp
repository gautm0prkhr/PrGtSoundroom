#pragma once

#include "prgt/engine/types.hpp"
#include "prgt/mixer/dsp_effects.hpp"
#include <memory>
#include <string>
#include <vector>

namespace prgt {

enum class LoomNodeKind : uint8_t {
    Input = 0,
    Effect = 1,
    Output = 2
};

struct LoomNode {
    int id = 0;
    LoomNodeKind kind = LoomNodeKind::Effect;
    std::string label;
    float posX = 0.0f;
    float posY = 0.0f;
    bool bypassed = false;
    std::unique_ptr<DspEffect> effect;
    AudioBuffer buffer;
};

struct LoomWire {
    int fromNodeId = 0;
    int toNodeId = 0;
    float gain = 1.0f; // 0..1.5 parallel send level
};

// PrGt Signal Loom — Real-Time Executable Parallel/Serial Modular Audio Graph
class SignalLoomGraph {
public:
    SignalLoomGraph();

    void prepare(double sampleRate, size_t maxFrames = 2048);
    void buildDefaultParallelPatch();

    int addEffectNode(const std::string& effectName, float x, float y);
    bool removeNode(int nodeId);
    bool connect(int fromId, int toId, float gain = 1.0f);
    bool disconnect(int fromId, int toId);
    void setWireGain(int fromId, int toId, float gain);

    bool enabled = false; // Toggleable per-track parallel Loom processing
    void process(AudioBuffer& ioBuffer, double bpm);

    std::vector<LoomNode>& nodes() { return nodes_; }
    const std::vector<LoomNode>& nodes() const { return nodes_; }
    std::vector<LoomWire>& wires() { return wires_; }
    const std::vector<LoomWire>& wires() const { return wires_; }

    LoomNode* findNode(int id);

private:
    bool createsCycle(int fromId, int toId) const;
    std::vector<int> topologicalOrder() const;

    double sampleRate_ = 48000.0;
    size_t maxFrames_ = 2048;
    int nextNodeId_ = 1;
    std::vector<LoomNode> nodes_;
    std::vector<LoomWire> wires_;
};

} // namespace prgt
