#include "router/webrtc/audio_webrtc_client.h"

#include <rtc/rtc.hpp>
#include <rtc/rtppacketizer.hpp>

#include <chrono>
#include <cstring>
#include <mutex>

namespace router::webrtc {
namespace {
using namespace std::chrono;
constexpr uint32_t AudioSsrc = 3333333;

class AudioFeedback final : public rtc::MediaHandler {
  public:
    void incoming(rtc::message_vector &messages, const rtc::message_callback &) override {
        for (const auto &msg : messages) {
            if (!msg || msg->type != rtc::Message::Control) {
                continue;
            }
            const auto epoch = system_clock::now().time_since_epoch();
            const auto seconds = duration_cast<std::chrono::seconds>(epoch);
            const auto fraction = duration_cast<microseconds>(epoch - seconds).count();
            const uint32_t arrival = (static_cast<uint32_t>(seconds.count() + 2208988800LL) << 16) |
                                     static_cast<uint32_t>(fraction * 65536 / 1000000);
            if (auto report = readReceiverReport(*msg, AudioSsrc, arrival)) {
                std::lock_guard lock(mutex_);
                report_ = report;
                updated_ = steady_clock::now();
            }
        }
    }

    std::optional<ReceiverReport> latest() const {
        std::lock_guard lock(mutex_);
        return steady_clock::now() - updated_ < 10s ? report_ : std::nullopt;
    }

  private:
    mutable std::mutex mutex_;
    steady_clock::time_point updated_{};
    std::optional<ReceiverReport> report_;
};
}  // namespace

struct AudioWebRtcClient::Impl {
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::Track> audioTrack;
    std::shared_ptr<rtc::RtpPacketizationConfig> rtp;
    std::shared_ptr<AudioFeedback> feedback = std::make_shared<AudioFeedback>();
};

AudioWebRtcClient::AudioWebRtcClient(const std::vector<std::string> &iceServers, IceCallback onCandidate)
    : impl_(std::make_unique<Impl>()) {
    rtc::Configuration config;
    config.disableAutoNegotiation = true;
    for (const auto &ice : iceServers) {
        config.iceServers.emplace_back(ice);
    }
    impl_->pc = std::make_shared<rtc::PeerConnection>(config);
    impl_->pc->onLocalCandidate([cb = std::move(onCandidate)](rtc::Candidate candidate) {
        cb(candidate.candidate(), candidate.mid());
    });

    constexpr uint8_t payloadType = 111;
    rtc::Description::Audio audio("audio", rtc::Description::Direction::SendOnly);
    audio.addOpusCodec(payloadType);
    audio.addSSRC(AudioSsrc, "vdocable");
    impl_->audioTrack = impl_->pc->addTrack(audio);
    impl_->rtp = std::make_shared<rtc::RtpPacketizationConfig>(
        AudioSsrc, "vdocable", payloadType, rtc::OpusRtpPacketizer::DefaultClockRate);
    auto packetizer = std::make_shared<rtc::OpusRtpPacketizer>(impl_->rtp);
    packetizer->addToChain(std::make_shared<rtc::RtcpSrReporter>(impl_->rtp));
    packetizer->addToChain(std::make_shared<rtc::RtcpNackResponder>());
    packetizer->addToChain(impl_->feedback);
    impl_->audioTrack->setMediaHandler(packetizer);
}

AudioWebRtcClient::~AudioWebRtcClient() {
    impl_->pc->resetCallbacks();
    impl_->pc->close();
}

std::string AudioWebRtcClient::createOffer() {
    impl_->pc->setLocalDescription(rtc::Description::Type::Offer);
    // libdatachannel sets the description synchronously. Trickle ICE keeps
    // this worker responsive while STUN is pending or unreachable.
    const auto desc = impl_->pc->localDescription();
    return desc ? std::string(*desc) : std::string{};
}

void AudioWebRtcClient::setAnswer(const std::string &sdp) {
    impl_->pc->setRemoteDescription(rtc::Description(sdp, rtc::Description::Type::Answer));
}

void AudioWebRtcClient::addRemoteCandidate(const std::string &candidate, const std::string &mid) {
    impl_->pc->addRemoteCandidate(rtc::Candidate(candidate, mid));
}

bool AudioWebRtcClient::disconnected() const {
    using State = rtc::PeerConnection::State;
    const auto state = impl_->pc->state();
    return state == State::Disconnected || state == State::Failed || state == State::Closed;
}

bool AudioWebRtcClient::hasActiveAudioTrack() const {
    return impl_->audioTrack->isOpen();
}

std::optional<ReceiverReport> AudioWebRtcClient::receiverReport() const {
    return impl_->feedback->latest();
}

bool AudioWebRtcClient::sendAudio(const std::vector<uint8_t> &data, int64_t pts100ns) {
    if (data.empty() || !hasActiveAudioTrack()) {
        return false;
    }
    rtc::binary bytes(data.size());
    std::memcpy(bytes.data(), data.data(), data.size());
    impl_->rtp->timestamp = static_cast<uint32_t>((pts100ns * 48) / 10000);
    try {
        return impl_->audioTrack->send(std::move(bytes));
    } catch (const std::exception &) {
        // The remote peer can close the track between isOpen() and send().
        return false;
    }
}

}  // namespace router::webrtc
