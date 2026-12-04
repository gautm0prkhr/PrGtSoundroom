// File: modules/sequencer/include/prgt/sequencer/automation.hpp
// Purpose: Piecewise Bezier/tension Modulation Curves targeting mixer and instrument parameters
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace prgt::sequencer {

enum class ModulationTargetType : uint8_t {
    StripGain,
    StripPan,
    StripEqLowGain,
    StripEqMidGain,
    StripEqHighGain,
    InstrumentParam
};

struct CurvePoint {
    double tick    = 0.0;
    float  value   = 0.5f;
    float  tension = 0.0f;
};

class ModulationCurve {
public:
    uint32_t             id          = 0;
    std::string          name        = "Mod Curve 1";
    ModulationTargetType targetType  = ModulationTargetType::InstrumentParam;
    uint32_t             targetIndex = 0;
    uint32_t             paramIndex  = 0;
    double               lengthTicks = 960.0 * 4.0;

    std::vector<CurvePoint> points{
        { 0.0,         0.2f, 0.0f },
        { 960.0 * 4.0, 0.8f, 0.0f }
    };

    void addOrUpdatePoint(double tick, float value, float tension = 0.0f) {
        const double t = std::max(0.0, tick);
        const float v = std::clamp(value, 0.0f, 1.0f);
        const float tn = std::clamp(tension, -1.0f, 1.0f);

        for (auto& pt : points) {
            if (std::fabs(pt.tick - t) < 1.0) {
                pt.value = v;
                pt.tension = tn;
                return;
            }
        }
        points.push_back({ t, v, tn });
        sortPoints();
    }

    void sortPoints() {
        std::sort(points.begin(), points.end(),
                  [](const CurvePoint& a, const CurvePoint& b) { return a.tick < b.tick; });
    }

    [[nodiscard]] float evaluate(double localTick) const noexcept {
        if (points.empty()) return 0.5f;
        if (localTick <= points.front().tick) return points.front().value;
        if (localTick >= points.back().tick)  return points.back().value;

        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const auto& p0 = points[i];
            const auto& p1 = points[i + 1];
            if (localTick >= p0.tick && localTick <= p1.tick) {
                const double span = p1.tick - p0.tick;
                if (span <= 1e-6) return p1.value;
                double u = (localTick - p0.tick) / span;
                const double exponent = std::pow(2.0, static_cast<double>(p0.tension) * 2.5);
                u = std::pow(std::clamp(u, 0.0, 1.0), exponent);
                return static_cast<float>(p0.value + (p1.value - p0.value) * u);
            }
        }
        return points.back().value;
    }
};

} // namespace prgt::sequencer
