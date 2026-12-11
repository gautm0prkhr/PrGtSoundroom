#pragma once

#include "prgt/engine/types.hpp"
#include <vector>

namespace prgt {

struct SeparatedStems {
    std::vector<float> drumsL, drumsR;
    std::vector<float> bassL, bassR;
    std::vector<float> vocalsL, vocalsR;
    std::vector<float> otherL, otherR;
    double sampleRate = 48000.0;
};

// PrGt Stem Splitter — DSP 4-Stem Separator (Crossover + Mid/Side + Transient/Harmonic Masking)
class StemSplitter {
public:
    static SeparatedStems separate4Stems(const std::vector<float>& inL,
                                         const std::vector<float>& inR,
                                         double sampleRate = 48000.0);
};

} // namespace prgt
