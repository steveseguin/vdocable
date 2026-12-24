#pragma once

#include "router/webrtc/receiver_report.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace router::webrtc {

// Negotiation belongs to the route worker. The capture thread keeps a shared
// owner while sending so neither the track nor its RTP state can be reset.
class AudioWebRtcClient {
  public:
    using IceCallback = std::function<void(std::string, std::string)>;

    AudioWebRtcClient(const std::vector<std::string> &iceServers, IceCallback onCandidate);
    ~AudioWebRtcClient();

    std::string createOffer();
    void setAnswer(const std::string &sdp);
    void addRemoteCandidate(const std::string &candidate, const std::string &mid);
    bool disconnected() const;
    bool hasActiveAudioTrack() const;
    std::optional<ReceiverReport> receiverReport() const;
    bool sendAudio(const std::vector<uint8_t> &data, int64_t pts100ns);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace router::webrtc
