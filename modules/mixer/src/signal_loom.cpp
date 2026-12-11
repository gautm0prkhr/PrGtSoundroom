#include "prgt/mixer/signal_loom.hpp"

#include <algorithm>
#include <map>
#include <queue>
#include <set>

namespace prgt {

SignalLoomGraph::SignalLoomGraph() {
    buildDefaultParallelPatch();
}

void SignalLoomGraph::prepare(double sampleRate, size_t maxFrames) {
    sampleRate_ = sampleRate;
    maxFrames_ = maxFrames;
    for (auto& n : nodes_) {
        n.buffer.resize(maxFrames);
        if (n.effect) n.effect->prepare(sampleRate);
    }
}

void SignalLoomGraph::buildDefaultParallelPatch() {
    nodes_.clear();
    wires_.clear();
    nextNodeId_ = 1;

    LoomNode inNode;
    inNode.id = nextNodeId_++;
    inNode.kind = LoomNodeKind::Input;
    inNode.label = "From Track In";
    inNode.posX = 20.0f;
    inNode.posY = 80.0f;
    inNode.buffer.resize(maxFrames_);
    nodes_.push_back(std::move(inNode));

    LoomNode outNode;
    outNode.id = nextNodeId_++;
    outNode.kind = LoomNodeKind::Output;
    outNode.label = "To Console Master";
    outNode.posX = 430.0f;
    outNode.posY = 80.0f;
    outNode.buffer.resize(maxFrames_);
    nodes_.push_back(std::move(outNode));

    const int fxA = addEffectNode("PrGt Reverb 2", 215.0f, 22.0f);
    const int fxB = addEffectNode("PrGt Delay 3", 215.0f, 132.0f);

    // Parallel Dry + Wet Reverb + Wet Delay routing
    connect(1, 2, 0.85f);
    connect(1, fxA, 0.65f);
    connect(1, fxB, 0.55f);
    connect(fxA, 2, 0.70f);
    connect(fxB, 2, 0.65f);
}

LoomNode* SignalLoomGraph::findNode(int id) {
    for (auto& n : nodes_) {
        if (n.id == id) return &n;
    }
    return nullptr;
}

int SignalLoomGraph::addEffectNode(const std::string& effectName, float x, float y) {
    LoomNode node;
    node.id = nextNodeId_++;
    node.kind = LoomNodeKind::Effect;
    node.label = effectName;
    node.posX = x;
    node.posY = y;
    node.effect = createBuiltInEffect(effectName, sampleRate_);
    node.buffer.resize(maxFrames_);
    const int id = node.id;
    nodes_.push_back(std::move(node));
    return id;
}

bool SignalLoomGraph::removeNode(int nodeId) {
    auto* n = findNode(nodeId);
    if (!n || n->kind != LoomNodeKind::Effect) return false;
    wires_.erase(std::remove_if(wires_.begin(), wires_.end(),
                                [nodeId](const LoomWire& w) {
                                    return w.fromNodeId == nodeId || w.toNodeId == nodeId;
                                }),
                 wires_.end());
    nodes_.erase(std::remove_if(nodes_.begin(), nodes_.end(),
                                [nodeId](const LoomNode& x) { return x.id == nodeId; }),
                 nodes_.end());
    return true;
}

bool SignalLoomGraph::createsCycle(int fromId, int toId) const {
    if (fromId == toId) return true;
    std::set<int> visited;
    std::queue<int> q;
    q.push(toId);
    visited.insert(toId);
    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        if (cur == fromId) return true;
        for (const auto& w : wires_) {
            if (w.fromNodeId == cur && !visited.count(w.toNodeId)) {
                visited.insert(w.toNodeId);
                q.push(w.toNodeId);
            }
        }
    }
    return false;
}

bool SignalLoomGraph::connect(int fromId, int toId, float gain) {
    if (!findNode(fromId) || !findNode(toId)) return false;
    if (createsCycle(fromId, toId)) return false;
    for (auto& w : wires_) {
        if (w.fromNodeId == fromId && w.toNodeId == toId) {
            w.gain = clampf(gain, 0.0f, 1.5f);
            return true;
        }
    }
    wires_.push_back({fromId, toId, clampf(gain, 0.0f, 1.5f)});
    return true;
}

bool SignalLoomGraph::disconnect(int fromId, int toId) {
    const size_t before = wires_.size();
    wires_.erase(std::remove_if(wires_.begin(), wires_.end(),
                                [fromId, toId](const LoomWire& w) {
                                    return w.fromNodeId == fromId && w.toNodeId == toId;
                                }),
                 wires_.end());
    return wires_.size() < before;
}

void SignalLoomGraph::setWireGain(int fromId, int toId, float gain) {
    for (auto& w : wires_) {
        if (w.fromNodeId == fromId && w.toNodeId == toId) {
            w.gain = clampf(gain, 0.0f, 1.5f);
            return;
        }
    }
}

std::vector<int> SignalLoomGraph::topologicalOrder() const {
    std::map<int, int> inDeg;
    for (const auto& n : nodes_) inDeg[n.id] = 0;
    for (const auto& w : wires_) {
        if (inDeg.count(w.toNodeId)) inDeg[w.toNodeId]++;
    }
    std::queue<int> q;
    for (const auto& kv : inDeg) {
        if (kv.second == 0) q.push(kv.first);
    }
    std::vector<int> order;
    while (!q.empty()) {
        const int u = q.front();
        q.pop();
        order.push_back(u);
        for (const auto& w : wires_) {
            if (w.fromNodeId == u && inDeg.count(w.toNodeId)) {
                if (--inDeg[w.toNodeId] == 0) q.push(w.toNodeId);
            }
        }
    }
    return order;
}

void SignalLoomGraph::process(AudioBuffer& ioBuffer, double bpm) {
    if (!enabled || nodes_.size() < 2) return;
    const size_t frames = ioBuffer.frames();

    for (auto& n : nodes_) {
        if (n.buffer.frames() != frames) n.buffer.resize(frames);
        else n.buffer.clear();
    }

    if (auto* inNode = findNode(1)) {
        inNode->buffer.left = ioBuffer.left;
        inNode->buffer.right = ioBuffer.right;
    }

    const auto order = topologicalOrder();
    for (int id : order) {
        auto* node = findNode(id);
        if (!node) continue;
        if (node->kind == LoomNodeKind::Effect && node->effect && !node->bypassed) {
            node->effect->process(node->buffer, bpm);
        }
        for (const auto& w : wires_) {
            if (w.fromNodeId == id && w.gain > 1e-4f) {
                if (auto* dst = findNode(w.toNodeId)) {
                    dst->buffer.addFrom(node->buffer, w.gain, w.gain);
                }
            }
        }
    }

    if (auto* outNode = findNode(2)) {
        ioBuffer.left = outNode->buffer.left;
        ioBuffer.right = outNode->buffer.right;
    }
}

} // namespace prgt
