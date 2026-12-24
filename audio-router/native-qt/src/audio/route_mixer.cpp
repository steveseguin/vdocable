#include "router/audio/route_mixer.h"

#include <algorithm>
#include <cmath>

namespace router::audio {

MixSettings checkedMix(int gainDb, int bitrateKbps, bool mono, bool muted) {
    if (std::find(BitratesKbps.begin(), BitratesKbps.end(), bitrateKbps) == BitratesKbps.end()) {
        bitrateKbps = DefaultBitrateKbps;
    }
    return {std::clamp(gainDb, MinGainDb, MaxGainDb), static_cast<uint16_t>(bitrateKbps), mono, muted};
}

Levels RouteMixer::process(std::span<float> samples, const MixSettings &settings) {
    Levels levels;
    if (samples.empty() || samples.size() % 2 != 0) {
        std::fill(samples.begin(), samples.end(), 0.0f);
        return levels;
    }

    // Cut immediately on mute. Smooth fader changes and fade back in over
    // 5 ms, even when capture delivers less than 5 ms in a single callback.
    if (settings.muted) {
        muted_ = true;
        gain_ = 0;
        rampRemaining_ = 0;
    } else if (!started_ || muted_ || targetDb_ != settings.gainDb) {
        targetDb_ = std::clamp(settings.gainDb, MinGainDb, MaxGainDb);
        target_ = std::pow(10.0f, targetDb_ / 20.0f);
        if (!started_) {
            gain_ = target_;
        }
        rampRemaining_ = gain_ == target_ ? 0 : 240;
        muted_ = false;
    }
    if (!started_ || settings.muted) {
        monoBlend_ = settings.mono ? 1.0f : 0.0f;
        monoRemaining_ = 0;
    } else if (mono_ != settings.mono) {
        monoRemaining_ = 240;
    }
    mono_ = settings.mono;
    started_ = true;

    double squares = 0;
    float inputPeak = 0;
    for (size_t i = 0; i < samples.size(); i += 2) {
        float left = std::isfinite(samples[i]) ? samples[i] : 0.0f;
        float right = std::isfinite(samples[i + 1]) ? samples[i + 1] : 0.0f;
        inputPeak = std::max(inputPeak, std::max(std::abs(left), std::abs(right)));
        if (monoRemaining_) {
            monoBlend_ += (float(mono_) - monoBlend_) / static_cast<float>(monoRemaining_--);
        }
        if (monoBlend_ > 0) {
            const float mid = left * 0.5f + right * 0.5f;
            left = std::lerp(left, mid, monoBlend_);
            right = std::lerp(right, mid, monoBlend_);
        }
        if (rampRemaining_) {
            gain_ += (target_ - gain_) / static_cast<float>(rampRemaining_--);
        }
        left *= gain_;
        right *= gain_;
        levels.clipped |= std::abs(left) > 1 || std::abs(right) > 1;
        left = samples[i] = std::clamp(left, -1.0f, 1.0f);
        right = samples[i + 1] = std::clamp(right, -1.0f, 1.0f);
        levels.peak = std::max(levels.peak, std::max(std::abs(left), std::abs(right)));
        squares += static_cast<double>(left) * left + static_cast<double>(right) * right;
    }
    levels.inputActive = inputPeak >= 0.0001f;
    levels.rms = static_cast<float>(std::sqrt(squares / samples.size()));
    return levels;
}

}  // namespace router::audio
