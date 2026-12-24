#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace router::webrtc {

struct ReceiverReport {
    double lossPercent = 0;
    int rttMs = -1;
};

struct RouteFeedback {
    int viewers = 0;
    int reporting = 0;
    double maxLossPercent = 0;
    int maxRttMs = -1;

    void addViewer(const std::optional<ReceiverReport> &report);
};

// Inspect only report blocks addressed to our media SSRC (RFC 3550 6.4).
std::optional<ReceiverReport> readReceiverReport(std::span<const std::byte> compound,
                                                 uint32_t ssrc, uint32_t arrivalNtp);

}  // namespace router::webrtc
