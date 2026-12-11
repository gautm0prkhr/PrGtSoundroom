#include "prgt/engine/stem_splitter.hpp"

#include <algorithm>
#include <cmath>

namespace prgt {

SeparatedStems StemSplitter::separate4Stems(const std::vector<float>& inL,
                                            const std::vector<float>& inR,
                                            double sampleRate) {
    SeparatedStems out;
    out.sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    const size_t n = inL.size();
    if (n == 0) return out;

    out.drumsL.assign(n, 0.0f); out.drumsR.assign(n, 0.0f);
    out.bassL.assign(n, 0.0f);  out.bassR.assign(n, 0.0f);
    out.vocalsL.assign(n, 0.0f); out.vocalsR.assign(n, 0.0f);
    out.otherL.assign(n, 0.0f); out.otherR.assign(n, 0.0f);

    const float aBass = clampf(static_cast<float>(kTwoPi * 175.0 / out.sampleRate), 0.001f, 0.5f);
    const float aVocHi = clampf(static_cast<float>(kTwoPi * 4400.0 / out.sampleRate), 0.005f, 0.9f);
    const float fastA = std::exp(-1.0f / static_cast<float>((std::max)(1.0, out.sampleRate * 0.004)));
    const float slowA = std::exp(-1.0f / static_cast<float>((std::max)(1.0, out.sampleRate * 0.060)));

    float lpBassL = 0.0f, lpBassR = 0.0f;
    float lpBass2L = 0.0f, lpBass2R = 0.0f;
    float lpVocL = 0.0f, lpVocR = 0.0f;
    float fastEnv = 0.0f, slowEnv = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float l = inL[i];
        const float r = (i < inR.size()) ? inR[i] : l;

        // 2-pole low-pass for sub/bass band (<175 Hz)
        lpBassL += aBass * (l - lpBassL);
        lpBass2L += aBass * (lpBassL - lpBass2L);
        lpBassR += aBass * (r - lpBassR);
        lpBass2R += aBass * (lpBassR - lpBass2R);

        // Vocal presence upper boundary (<4.4 kHz)
        lpVocL += aVocHi * (l - lpVocL);
        lpVocR += aVocHi * (r - lpVocR);

        const float bassL = lpBass2L;
        const float bassR = lpBass2R;
        const float midBandL = lpVocL - lpBass2L;
        const float midBandR = lpVocR - lpBass2R;
        const float airL = l - lpVocL;
        const float airR = r - lpVocR;

        // Transient detector separates percussive hits (Drums) from sustained material
        const float absSig = (std::max)(std::fabs(l), std::fabs(r));
        fastEnv = absSig + fastA * (fastEnv - absSig);
        slowEnv = absSig + slowA * (slowEnv - absSig);
        const float transientMask = clampf((fastEnv - slowEnv) * 4.5f, 0.0f, 1.0f);

        // Center-panned (Mid) isolation inside vocal band (175 Hz - 4.4 kHz)
        const float centerMid = 0.5f * (midBandL + midBandR);
        const float sideMid = 0.5f * (midBandL - midBandR);
        const float sustainedMask = 1.0f - transientMask;

        // 1. Drums: transient portion of full band + snappy air transients
        out.drumsL[i] = l * transientMask + airL * 0.35f * transientMask;
        out.drumsR[i] = r * transientMask + airR * 0.35f * transientMask;

        // 2. Bass: sustained low-end energy (<175 Hz)
        out.bassL[i] = bassL * sustainedMask;
        out.bassR[i] = bassR * sustainedMask;

        // 3. Vocals: sustained center-panned mid-band energy
        out.vocalsL[i] = centerMid * sustainedMask;
        out.vocalsR[i] = centerMid * sustainedMask;

        // 4. Other: stereo side instruments + sustained high harmonics/air
        out.otherL[i] = (sideMid + airL) * sustainedMask;
        out.otherR[i] = (-sideMid + airR) * sustainedMask;
    }

    return out;
}

} // namespace prgt
