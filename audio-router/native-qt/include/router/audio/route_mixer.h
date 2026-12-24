#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace router::audio {

inline constexpr int MinGainDb = -60;
inline constexpr int MaxGainDb = 18;
inline constexpr std::array BitratesKbps{64, 96, 128, 192, 256, 320};
inline constexpr int DefaultBitrateKbps = 192;

// The publisher snapshots all four controls in one atomic load per chunk.
struct MixSettings {
    int gainDb = 0;
    uint16_t bitrateKbps = DefaultBitrateKbps;
    bool mono = false;
    bool muted = false;
};

MixSettings checkedMix(int gainDb, int bitrateKbps, bool mono, bool muted);

struct Levels {
    float rms = 0;
    float peak = 0;
    bool clipped = false;
    bool inputActive = false;
};

class RouteMixer {
  public:
    // Interleaved stereo at 48 kHz. Only the capture thread owns this state.
    Levels process(std::span<float> samples, const MixSettings &settings);

  private:
    float gain_ = 1;
    float target_ = 1;
    int targetDb_ = 0;
    unsigned rampRemaining_ = 0;
    float monoBlend_ = 0;
    unsigned monoRemaining_ = 0;
    bool mono_ = false;
    bool started_ = false;
    bool muted_ = false;
};

}  // namespace router::audio
