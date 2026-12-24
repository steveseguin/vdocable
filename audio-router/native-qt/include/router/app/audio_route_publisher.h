#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "router/app/source_info.h"
#include "router/audio/route_mixer.h"
#include "router/webrtc/receiver_report.h"

namespace router::app {

struct StartOptions {
    std::string room;
    std::string password;
    std::string label;
    std::string streamId;
    std::string server = "wss://wss.vdo.ninja";
    std::string salt = "vdo.ninja";
    int maxViewers = 8;
    std::vector<std::string> iceServers = {"stun:stun.l.google.com:19302"};
    std::chrono::milliseconds answerTimeout{25000};
};

class AudioRoutePublisher {
  public:
    AudioRoutePublisher() = default;
    ~AudioRoutePublisher();

    static std::vector<SourceInfo> listAudioSources();
    static std::string formatSourceLabel(const SourceInfo &source);

    // A successful start schedules capture. The UI can stop a connecting
    // route, and isLive() only becomes true after a successful publish.
    bool start(const SourceInfo &source, const StartOptions &options);
    void stop();

    bool isRunning() const;
    bool isLive() const;
    int viewerCount() const;
    webrtc::RouteFeedback feedback() const;
    void setMix(audio::MixSettings mix);
    audio::Levels levels() const;
    std::string status() const;
    std::string shareLink() const;
    std::string lastError() const;

  private:
    struct Session;
    void setState(std::string status, std::string link = {}, bool error = false);

    std::atomic<bool> running_{false};
    std::atomic<audio::MixSettings> mix_{audio::MixSettings{}};
    std::atomic<int64_t> lastInputMs_{0};
    std::atomic<int64_t> lastOutputMs_{0};
    std::atomic<int64_t> lastClipMs_{0};
    webrtc::RouteFeedback feedback_;
    std::atomic<float> audioLevelRms_{0.0f};
    std::atomic<float> audioPeak_{0.0f};
    mutable std::mutex stateMutex_;
    std::string status_ = "Stopped";
    std::string shareLink_;
    std::string lastError_;
    std::jthread worker_;
};

}  // namespace router::app
