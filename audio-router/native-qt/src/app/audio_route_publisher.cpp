#include "router/app/audio_route_publisher.h"

#include "router/util/router_text.h"
#include "router/webrtc/audio_webrtc_client.h"
#include "versus/audio/audio_format_converter.h"
#include "versus/audio/opus_encoder.h"
#include "versus/signaling/vdo_signaling.h"

#include <windows.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <utility>

namespace router::app {
using namespace std::chrono_literals;

static int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

AudioRoutePublisher::~AudioRoutePublisher() {
    stop();
}

std::vector<SourceInfo> AudioRoutePublisher::listAudioSources() {
    versus::audio::WindowAudioCaptureCore capture;
    const auto sessions = capture.GetAudioSessions();

    std::map<uint32_t, SourceInfo> deduped;
    for (const auto &session : sessions) {
        if (session.processId == 0) {
            continue;
        }

        auto &entry = deduped[session.processId];
        entry.processId = session.processId;
        entry.active = entry.active || session.active;

        const std::string displayName = router::util::trimCopy(session.displayName);
        const std::string executableName = router::util::trimCopy(session.executableName);
        if (!displayName.empty() && (entry.displayName.empty() || session.active)) {
            entry.displayName = displayName;
        }
        if (!executableName.empty()) {
            entry.executableName = executableName;
        }
    }

    std::vector<SourceInfo> sources;
    sources.reserve(deduped.size());
    for (auto &[pid, source] : deduped) {
        std::unique_ptr<void, decltype(&CloseHandle)> process(
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
        FILETIME created{}, exited{}, kernel{}, user{};
        if (process && GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) {
            source.createdAt = (uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime;
        }
        sources.push_back(std::move(source));
    }

    std::sort(sources.begin(), sources.end(), [](const SourceInfo &a, const SourceInfo &b) {
        if (a.active != b.active) {
            return a.active > b.active;
        }
        return router::util::preferredDisplayName(a) < router::util::preferredDisplayName(b);
    });
    return sources;
}

std::string AudioRoutePublisher::formatSourceLabel(const SourceInfo &source) {
    return router::util::formatSourceLabel(source);
}

// The route worker owns signaling and all changes to the viewer list. Library
// callbacks post values to a per-connection inbox and never call the publisher.
// Retired sockets cannot affect the next connection or a restarted route.
struct AudioRoutePublisher::Session {
    using Clock = std::chrono::steady_clock;
    using Client = router::webrtc::AudioWebRtcClient;
    using ClientList = std::vector<std::shared_ptr<Client>>;
    using Event = std::function<void(Session &)>;
    using Candidate = versus::signaling::SignalCandidate;

    struct Inbox {
        std::mutex mutex;
        std::condition_variable_any ready;
        std::deque<Event> pending;
        std::string collision;

        void post(Event event) {
            std::lock_guard lock(mutex);
            if (pending.size() < 512) {
                pending.push_back(std::move(event));
                ready.notify_one();
            }
        }

        void alert(const std::string &message) {
            if (router::util::isStreamIdInUseAlert(message)) {
                std::lock_guard lock(mutex);
                collision = message;
                ready.notify_one();
            } else if (!message.empty()) {
                post([message](Session &s) {
                    s.showStatus(message);
                    s.noticeUntil = Clock::now() + 4s;
                });
            }
        }

        std::string takeCollision() {
            std::lock_guard lock(mutex);
            return std::exchange(collision, {});
        }
    };

    struct Peer {
        std::string session;
        std::shared_ptr<Client> client;
        Clock::time_point deadline;
        bool answered = false;
        std::vector<Candidate> local;
        std::vector<Candidate> remote;
    };

    AudioRoutePublisher &owner;
    StartOptions options;
    std::stop_token stop;
    HANDLE process;
    versus::audio::WindowAudioCaptureCore capture;
    versus::audio::OpusEncoder encoder;
    versus::audio::AudioResamplerState resampler;
    versus::audio::AudioEncoderConfig format;
    router::audio::RouteMixer mixer;
    bool muted = false;
    bool resetEncoder = false;
    std::atomic<bool> encoderFailed{false};
    int64_t frames = 0;
    std::map<std::string, std::shared_ptr<Peer>> peers;
    std::atomic<std::shared_ptr<const ClientList>> tracks;
    std::shared_ptr<Inbox> inbox;
    std::unique_ptr<versus::signaling::VdoSignaling> signaling;
    std::string link;
    std::string failure;
    Clock::time_point noticeUntil{};
    bool full = false;
    uint64_t sessionNumber = 0;

    Session(AudioRoutePublisher &publisher, StartOptions settings, std::stop_token token, HANDLE handle)
        : owner(publisher), options(std::move(settings)), stop(token), process(handle) {}

    ~Session() {
        // Drain the capture callback before destroying the encoder or tracks.
        capture.StopCapture();
    }

    void showStatus(const std::string &status) {
        owner.setState(status, link);
    }

    bool cancelled() const {
        return stop.stop_requested() || encoderFailed.load() || WaitForSingleObject(process, 0) != WAIT_TIMEOUT;
    }

    void updateTracks() {
        auto next = std::make_shared<ClientList>();
        for (const auto &[_, peer] : peers) {
            if (peer->answered) {
                next->push_back(peer->client);
            }
        }
        tracks.store(std::move(next));
        if (full && static_cast<int>(peers.size()) < options.maxViewers) {
            full = false;
            if (!link.empty()) {
                showStatus("Live");
            }
        }
    }

    void expirePeers() {
        const auto now = Clock::now();
        if (!link.empty() && noticeUntil != Clock::time_point{} && now >= noticeUntil) {
            noticeUntil = {};
            showStatus(full ? "Live - viewer limit reached" : "Live");
        }
        const auto removed = std::erase_if(peers, [now](const auto &entry) {
            const auto &peer = *entry.second;
            return peer.client->disconnected() ||
                   (now >= peer.deadline && !peer.client->hasActiveAudioTrack());
        });
        if (removed) {
            updateTracks();
        }
        webrtc::RouteFeedback feedback;
        for (const auto &[_, peer] : peers) {
            if (peer->answered && peer->client->hasActiveAudioTrack()) {
                feedback.addViewer(peer->client->receiverReport());
            }
        }
        std::lock_guard lock(owner.stateMutex_);
        owner.feedback_ = feedback;
    }

    void remove(const std::string &uuid) {
        if (peers.erase(uuid)) {
            updateTracks();
        }
    }

    void offer(const std::string &uuid, std::string session) {
        if (uuid.empty()) {
            return;
        }
        expirePeers();
        // The protocol has no offer ID beyond UUID/session. Keep the
        // outstanding transport so a delayed answer still reaches its owner.
        const auto existing = peers.find(uuid);
        if (existing != peers.end() && !existing->second->answered &&
            (session.empty() || existing->second->session == session)) {
            return;
        }
        if (!peers.contains(uuid) && options.maxViewers > 0 &&
            static_cast<int>(peers.size()) >= options.maxViewers) {
            full = true;
            showStatus("Live - viewer limit reached");
            return;
        }

        auto peer = std::make_shared<Peer>();
        peer->session = session.empty() ? "session_" + std::to_string(++sessionNumber) : std::move(session);
        peer->deadline = Clock::now() + options.answerTimeout;
        std::weak_ptr<Peer> weak = peer;
        std::weak_ptr<Inbox> destination = inbox;
        peer->client = std::make_shared<Client>(options.iceServers,
            [destination, weak, uuid](std::string candidate, std::string mid) {
                if (auto queue = destination.lock()) {
                    queue->post([weak, uuid, candidate = std::move(candidate), mid = std::move(mid)](Session &s) {
                        auto current = weak.lock();
                        if (!current || candidate.empty()) {
                            return;
                        }
                        Candidate ice;
                        ice.uuid = uuid;
                        ice.session = current->session;
                        ice.candidate = candidate;
                        ice.mid = mid;
                        ice.type = candidate.find(" typ relay") != std::string::npos ? "relay" : "local";
                        if (current->answered) {
                            s.signaling->sendCandidate(ice);
                        } else {
                            current->local.push_back(std::move(ice));
                        }
                    });
                }
            });

        versus::signaling::SignalOffer description;
        description.uuid = uuid;
        description.session = peer->session;
        description.streamId = options.streamId;
        description.sdp = peer->client->createOffer();
        if (!description.sdp.empty() && signaling->sendOffer(description)) {
            // A new session for this viewer supersedes its old transport.
            peers[uuid] = std::move(peer);
            updateTracks();
        }
    }

    void addRemote(Peer &peer, const Candidate &candidate) {
        try {
            peer.client->addRemoteCandidate(candidate.candidate, candidate.mid);
        } catch (const std::exception &) {
            spdlog::warn("[AudioRoute] Invalid remote ICE candidate");
        }
    }

    void answer(const versus::signaling::SignalAnswer &answer) {
        auto it = peers.find(answer.uuid);
        if (it == peers.end() || it->second->answered || it->second->session != answer.session) {
            return;
        }
        auto &peer = *it->second;
        try {
            peer.client->setAnswer(answer.sdp);
        } catch (const std::exception &) {
            remove(answer.uuid);
            spdlog::warn("[AudioRoute] Rejected invalid answer");
            return;
        }
        peer.answered = true;
        peer.deadline = Clock::now() + 30s;
        for (const auto &candidate : peer.remote) {
            addRemote(peer, candidate);
        }
        for (const auto &candidate : peer.local) {
            signaling->sendCandidate(candidate);
        }
        peer.local.clear();
        peer.remote.clear();
        updateTracks();
    }

    void receiveCandidate(const Candidate &candidate) {
        auto it = peers.find(candidate.uuid);
        if (it == peers.end() || it->second->session != candidate.session) {
            return;
        }
        auto &peer = *it->second;
        if (peer.answered) {
            addRemote(peer, candidate);
        } else if (peer.remote.size() < 64) {
            peer.remote.push_back(candidate);
        }
    }

    void setupSignaling() {
        signaling = std::make_unique<versus::signaling::VdoSignaling>();
        inbox = std::make_shared<Inbox>();
        signaling->onAlert([q = inbox](const auto &message) { q->alert(message); });
        signaling->onOfferRequest([q = inbox](const auto &uuid, const auto &session, const auto &) {
            q->post([uuid, session](Session &s) { s.offer(uuid, session); });
        });
        signaling->onPeerCleanup([q = inbox](const auto &uuid, const auto &) {
            q->post([uuid](Session &s) { s.remove(uuid); });
        });
        signaling->onIceRestartRequest([q = inbox](const auto &uuid, const auto &, const auto &) {
            q->post([uuid](Session &s) {
                const auto it = s.peers.find(uuid);
                if (it != s.peers.end()) {
                    s.offer(uuid, it->second->session);
                }
            });
        });
        signaling->onAnswer([q = inbox](const auto &answer) {
            q->post([answer](Session &s) { s.answer(answer); });
        });
        signaling->onCandidate([q = inbox](const auto &candidate) {
            q->post([candidate](Session &s) { s.receiveCandidate(candidate); });
        });
    }

    bool connectAndPublish() {
        setupSignaling();
        signaling->setPassword(options.password);
        if (router::util::isEncryptionDisabled(options.password)) {
            signaling->disableEncryption();
        }
        if (!signaling->connect(options.server, [this]() { return cancelled(); })) {
            failure = "Failed to connect to signaling server.";
            return false;
        }
        if (!options.room.empty()) {
            versus::signaling::RoomConfig room;
            room.room = options.room;
            room.password = options.password;
            room.streamId = options.streamId;
            room.label = options.label;
            room.salt = options.salt;
            if (!signaling->joinRoom(room)) {
                failure = "Failed to join room.";
                return false;
            }
        }
        if (!signaling->publish(options.streamId, options.label)) {
            failure = "Failed to publish stream.";
            return false;
        }
        options.streamId = signaling->getStreamId();
        link = signaling->getViewUrl();
        failure.clear();
        return true;
    }

    void dispatch() {
        std::deque<Event> events;
        {
            std::unique_lock lock(inbox->mutex);
            inbox->ready.wait_for(lock, stop, 100ms, [this] {
                return !inbox->pending.empty() || !inbox->collision.empty();
            });
            events.swap(inbox->pending);
        }
        expirePeers();
        for (auto &event : events) {
            if (cancelled() || !signaling->isConnected()) {
                break;
            }
            try {
                event(*this);
            } catch (const std::exception &e) {
                spdlog::warn("[AudioRoute] Viewer negotiation failed: {}", e.what());
            }
        }
    }

    void publish() {
        int attempt = 0;
        bool published = false;
        while (!cancelled() && capture.IsCapturing()) {
            const bool connected = connectAndPublish();
            const auto connectedAt = Clock::now();
            if (connected) {
                published = true;
                while (!cancelled() && capture.IsCapturing() && signaling->isConnected()) {
                    failure = inbox->takeCollision();
                    if (!failure.empty()) {
                        return;
                    }
                    if (!owner.isLive()) {
                        showStatus("Live");
                    }
                    dispatch();
                }
            }

            // Retire the socket and drain its callbacks before deciding whether
            // a drop during publish was a collision or a retryable disconnect.
            signaling.reset();
            if (const auto collision = inbox->takeCollision(); !collision.empty()) {
                failure = collision;
                return;
            }
            if (cancelled() || !published || !capture.IsCapturing()) {
                return;
            }
            if (connected && Clock::now() - connectedAt > 15s) {
                attempt = 0;
            }
            link.clear();
            failure.clear();
            noticeUntil = {};
            showStatus("Reconnecting to signaling...");
            std::erase_if(peers, [](const auto &entry) { return !entry.second->answered; });
            updateTracks();
            const auto retryAt = Clock::now() + std::chrono::milliseconds(router::util::reconnectDelayMs(++attempt));
            while (!cancelled() && capture.IsCapturing() && Clock::now() < retryAt) {
                expirePeers();
                std::this_thread::sleep_for(50ms);
            }
        }
    }

    void audio(versus::audio::StreamChunk &&chunk) {
        const auto mix = owner.mix_.load();
        if (mix.muted != muted) {
            // Drop both interpolation history and any partially encoded frame
            // at the privacy boundary. Silence still travels on the same track.
            resampler = {};
            resetEncoder = true;
            muted = mix.muted;
        }
        auto samples = versus::audio::normalizeAudioForOpus(chunk, &resampler);
        const auto level = mixer.process(samples, mix);
        const int64_t now = nowMs();
        if (level.inputActive) {
            owner.lastInputMs_.store(now);
        }
        if (level.clipped) {
            owner.lastClipMs_.store(now);
        }
        owner.audioLevelRms_.store(muted ? 0.0f : level.rms);
        owner.audioPeak_.store(muted ? 0.0f : std::max(level.peak, owner.audioPeak_.load() * 0.95f));
        owner.lastOutputMs_.store(now);

        const auto current = tracks.load();
        if (!current || std::none_of(current->begin(), current->end(),
                                     [](const auto &client) { return client->hasActiveAudioTrack(); })) {
            resetEncoder = true;
            return;
        }

        if (resetEncoder) {
            format.bitrate = mix.bitrateKbps;
            if (!encoder.initialize(format)) {
                encoderFailed.store(true);
                return;
            }
            resetEncoder = false;
        } else if (format.bitrate != mix.bitrateKbps) {
            if (!encoder.setBitrate(mix.bitrateKbps)) {
                encoderFailed.store(true);
                return;
            }
            format.bitrate = mix.bitrateKbps;
        }
        const auto pts = frames * 10000000LL / 48000;
        frames += static_cast<int64_t>(samples.size() / 2);
        if (!encoder.encode(samples, 48000, 2, pts)) {
            encoderFailed.store(true);
        }
    }

    std::string run(uint32_t processId) {
        format.sampleRate = 48000;
        format.channels = 2;
        format.bitrate = owner.mix_.load().bitrateKbps;
        if (!encoder.initialize(format)) {
            return "Failed to initialize Opus encoder.";
        }
        encoder.setPacketCallback([this](const auto &packet) {
            // Keep each client alive through send(), even if the worker removes
            // that viewer or replaces the session while this packet is in flight.
            const auto current = tracks.load();
            for (const auto &client : *current) {
                if (!muted && owner.mix_.load().muted) {
                    break;
                }
                client->sendAudio(packet.data, packet.pts);
            }
        });

        const auto result = capture.StartStreamCapture(processId, [this](auto &&chunk) {
            audio(std::move(chunk));
        });
        if (!result.success) {
            return result.error.empty() ? "Failed to start process audio capture." : result.error;
        }
        owner.setState("Connecting to signaling...");
        publish();
        if (encoderFailed.load()) {
            return "Audio encoding failed. Check the source and restart this route.";
        }
        if (cancelled()) {
            return "Audio source ended. Select the new source and use Replace Source.";
        }
        if (!capture.IsCapturing() && !router::util::isStreamIdInUseAlert(failure)) {
            return "Audio capture stopped.";
        }
        return failure.empty() ? "Audio capture stopped." : failure;
    }
};

bool AudioRoutePublisher::start(const SourceInfo &source, const StartOptions &options) {
    stop();
    // Hold the process handle across validation and capture. A reused PID
    // must never switch the selected app underneath a running route.
    std::unique_ptr<void, decltype(&CloseHandle)> process(OpenProcess(SYNCHRONIZE, FALSE, source.processId), CloseHandle);
    const auto sources = listAudioSources();
    if (!process || std::none_of(sources.begin(), sources.end(), [&source](const SourceInfo &current) {
            return router::util::matchesAudioSource(source, current);
        })) {
        setState("Audio source unavailable. Select the app and use Replace Source.", {}, true);
        return false;
    }

    setState("Starting capture...");
    running_.store(true);
    worker_ = std::jthread([this, source, options, process = std::move(process)](std::stop_token stop) {
        std::string error;
        try {
            Session session(*this, options, stop, process.get());
            if (session.options.label.empty()) {
                session.options.label = router::util::preferredDisplayName(source);
            }
            error = session.run(source.processId);
        } catch (const std::exception &e) {
            spdlog::warn("[AudioRoute] Could not start or maintain route: {}", e.what());
            error = "Route failed. Check the source and signaling server.";
        }
        audioLevelRms_.store(0.0f);
        audioPeak_.store(0.0f);
        lastInputMs_.store(0);
        lastOutputMs_.store(0);
        lastClipMs_.store(0);
        {
            std::lock_guard lock(stateMutex_);
            feedback_ = {};
        }
        if (!stop.stop_requested()) {
            setState(error, {}, true);
        }
        running_.store(false);
    });
    return true;
}

void AudioRoutePublisher::stop() {
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    setState("Stopped");
}

bool AudioRoutePublisher::isRunning() const {
    return running_.load();
}

bool AudioRoutePublisher::isLive() const {
    std::lock_guard lock(stateMutex_);
    return !shareLink_.empty();
}

int AudioRoutePublisher::viewerCount() const {
    return feedback().viewers;
}

webrtc::RouteFeedback AudioRoutePublisher::feedback() const {
    std::lock_guard lock(stateMutex_);
    return feedback_;
}

void AudioRoutePublisher::setMix(audio::MixSettings mix) {
    mix_.store(audio::checkedMix(mix.gainDb, mix.bitrateKbps, mix.mono, mix.muted));
}

audio::Levels AudioRoutePublisher::levels() const {
    const auto now = nowMs();
    const auto recent = [now](int64_t at, int ms) { return at != 0 && now - at < ms; };
    audio::Levels levels;
    levels.inputActive = recent(lastInputMs_.load(), 2500);
    if (!mix_.load().muted && recent(lastOutputMs_.load(), 500)) {
        levels.rms = audioLevelRms_.load();
        levels.peak = audioPeak_.load();
        levels.clipped = recent(lastClipMs_.load(), 1800);
    }
    return levels;
}

std::string AudioRoutePublisher::status() const {
    std::lock_guard lock(stateMutex_);
    return status_;
}

std::string AudioRoutePublisher::shareLink() const {
    std::lock_guard lock(stateMutex_);
    return shareLink_;
}

std::string AudioRoutePublisher::lastError() const {
    std::lock_guard lock(stateMutex_);
    return lastError_;
}

void AudioRoutePublisher::setState(std::string status, std::string link, bool error) {
    std::lock_guard lock(stateMutex_);
    status_ = std::move(status);
    shareLink_ = std::move(link);
    lastError_ = error ? status_ : std::string{};
}

}  // namespace router::app
