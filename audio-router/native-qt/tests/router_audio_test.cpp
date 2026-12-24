#include "router/audio/route_mixer.h"
#include "router/webrtc/receiver_report.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
void check(bool ok, const char *message) {
    if (!ok) {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

void testMixer() {
    using namespace router::audio;
    const auto bad = checkedMix(900, -1, true, false);
    check(bad.gainDb == MaxGainDb && bad.bitrateKbps == DefaultBitrateKbps, "invalid settings");
    check(checkedMix(-100, 64, false, true).gainDb == MinGainDb, "minimum gain");

    std::array<float, 4> data{0.25f, -0.5f, 0.0f, 0.5f};
    const auto original = data;
    RouteMixer mixer;
    auto levels = mixer.process(data, {});
    check(data == original && levels.peak == 0.5f && levels.rms == 0.375f && levels.inputActive,
          "unity stereo must preserve the input");
    std::array<float, 480> leftOnly{};
    for (size_t i = 0; i < leftOnly.size(); i += 2) {
        leftOnly[i] = 1;
    }
    auto mono = checkedMix(0, 192, true, false);
    mixer.process(leftOnly, mono);
    check(leftOnly[0] > 0.99f && leftOnly[1] < 0.01f && leftOnly.back() == 0.5f,
          "stereo to mono should fade across five milliseconds");
    data = {1, -1, 0.5f, 0};
    mixer.process(data, mono);
    check(data[0] == 0 && data[1] == 0 && data[2] == 0.25f && data[3] == 0.25f, "mono fold-down");
    data = {1, -1, 1, -1};
    levels = mixer.process(data, checkedMix(12, 192, false, true));
    check(data == std::array<float, 4>{} && levels.inputActive && levels.peak == 0 && levels.rms == 0,
          "mute must be immediate while still detecting input");
    std::array<float, 240> ramp;
    ramp.fill(1);
    mixer.process(ramp, {});
    check(ramp[0] < 0.01f && std::abs(ramp.back() - 0.5f) < 0.001f, "first half of fade in");
    ramp.fill(1);
    mixer.process(ramp, {});
    check(ramp.back() == 1 && ramp.front() > 0.5f, "ramp state across callbacks");
    RouteMixer gain;
    data = {0.25f, 0.25f, 1, -1};
    levels = gain.process(data, checkedMix(6, 128, false, false));
    check(std::abs(data[0] - 0.4988f) < 0.001f && data[2] == 1 && data[3] == -1 &&
          levels.clipped && levels.peak == 1, "dB scaling and clipping");
    data = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0, 0};
    levels = gain.process(data, {});
    check(!levels.inputActive && levels.peak == 0 && levels.rms == 0, "invalid samples");
}

void testFeedback() {
    using namespace router::webrtc;
    // An empty report followed by a report for SSRC 42, with 1/8 loss.
    std::array<uint8_t, 40> data{0x80, 201, 0, 1, 0, 0, 0, 1,
                                 0x81, 201, 0, 7, 0, 0, 0, 2, 0, 0, 0, 42, 32};
    data[32] = 0xff;
    data[33] = 0xff;
    data[34] = 0xc0;
    data[38] = 0x30;
    const auto bytes = std::as_bytes(std::span(data));
    const auto report = readReceiverReport(bytes, 42, 0x1000);
    check(report && report->lossPercent == 12.5 && report->rttMs == 125, "compound report and clock wrap");
    check(!readReceiverReport(bytes, 43, 0), "foreign SSRC");
    for (size_t n = 0; n < data.size(); ++n) {
        check(!readReceiverReport(bytes.first(n), 42, 0), "truncated feedback");
    }
    data[32] = data[33] = data[34] = 0;
    auto unknown = readReceiverReport(bytes, 42, 0x1000);
    check(unknown && unknown->rttMs == -1, "absent sender report is not zero latency");
    data[8] = 0xa1;
    data.back() = 4;
    check(!readReceiverReport(bytes, 42, 0), "padding hiding part of a report");
    data[8] = 0x82;
    check(!readReceiverReport(bytes, 42, 0), "impossible count");
    RouteFeedback summary;
    summary.addViewer(std::nullopt);
    summary.addViewer(report);
    summary.addViewer(ReceiverReport{0, 300});
    check(summary.viewers == 3 && summary.reporting == 2 && summary.maxLossPercent == 12.5 &&
          summary.maxRttMs == 300, "worst reported values across viewers");
}
}  // namespace

int main() {
    testMixer();
    testFeedback();
}
