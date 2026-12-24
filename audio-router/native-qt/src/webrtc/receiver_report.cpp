#include "router/webrtc/receiver_report.h"

#include <algorithm>

namespace router::webrtc {

void RouteFeedback::addViewer(const std::optional<ReceiverReport> &report) {
    ++viewers;
    if (report) {
        ++reporting;
        maxLossPercent = std::max(maxLossPercent, report->lossPercent);
        maxRttMs = std::max(maxRttMs, report->rttMs);
    }
}

namespace {
uint32_t read32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
}  // namespace

std::optional<ReceiverReport> readReceiverReport(std::span<const std::byte> compound,
                                                 uint32_t ssrc, uint32_t arrivalNtp) {
    std::optional<ReceiverReport> result;
    while (!compound.empty()) {
        const auto *p = reinterpret_cast<const uint8_t *>(compound.data());
        if (compound.size() < 4 || p[0] >> 6 != 2) {
            return {};
        }
        const size_t size = (1u + (p[2] << 8) + p[3]) * 4;
        if (size > compound.size()) {
            return {};
        }
        size_t content = size;
        if ((p[0] & 0x20) != 0) {
            const size_t padding = p[size - 1];
            if (size != compound.size() || !padding || padding > size - 4) {
                return {};
            }
            content -= padding;
        }
        if (p[1] == 200 || p[1] == 201) {
            const size_t header = p[1] == 200 ? 28 : 8;
            const unsigned count = p[0] & 0x1f;
            if (content < header + count * 24) {
                return {};
            }
            for (unsigned i = 0; i < count; ++i) {
                const auto *block = p + header + 24 * i;
                if (read32(block) != ssrc) {
                    continue;
                }
                // Subtraction in compact NTP units wraps every 65536 seconds.
                const uint32_t lastSr = read32(block + 16);
                const uint32_t elapsed = arrivalNtp - lastSr - read32(block + 20);
                const int rtt = lastSr && elapsed < 10u * 65536
                    ? static_cast<int>((elapsed * 1000u + 32768) / 65536) : -1;
                result = ReceiverReport{block[4] * (100.0 / 256), rtt};
            }
        }
        compound = compound.subspan(size);
    }
    return result;
}

}  // namespace router::webrtc
