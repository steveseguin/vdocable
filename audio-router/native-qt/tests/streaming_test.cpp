#include "router/app/audio_route_publisher.h"

#include <rtc/rtc.hpp>
#include <rtc/rtp.hpp>
#include <nlohmann/json.hpp>
#include <opus.h>
#include <windows.h>
#include <mmsystem.h>

#include <QCoreApplication>
#include <QProcess>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

#ifndef VDO_TEST_WASAPI
namespace versus::audio {
void failTestCapture();
bool loadTestInput();
}
#endif

namespace {
using namespace std::chrono_literals;
using json = nlohmann::json;
using router::app::AudioRoutePublisher;

void check(bool condition, const std::string &message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template<typename F>
void waitFor(F condition, const std::string &message, std::chrono::milliseconds timeout = 6s) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!condition()) {
        check(std::chrono::steady_clock::now() < end, message);
        std::this_thread::sleep_for(10ms);
    }
}

// The hardware run captures only these child processes, never desktop audio.
int silentSource() {
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
    HWAVEOUT device = nullptr;
    check(waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR,
          "could not open Windows output device");
    char silence[19200]{};
    WAVEHDR buffer{};
    buffer.lpData = silence;
    buffer.dwBufferLength = sizeof(silence);
    buffer.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
    buffer.dwLoops = 1200;
    check(waveOutPrepareHeader(device, &buffer, sizeof(buffer)) == MMSYSERR_NOERROR &&
          waveOutWrite(device, &buffer, sizeof(buffer)) == MMSYSERR_NOERROR, "cannot start silent source");
    std::cout << "ready" << std::endl;
    std::cin.get();
    waveOutReset(device);
    waveOutUnprepareHeader(device, &buffer, sizeof(buffer));
    waveOutClose(device);
    return 0;
}

struct Source {
    QProcess child;
    router::app::SourceInfo info;

    explicit Source(bool hardware) {
        uint32_t id = GetCurrentProcessId();
        if (hardware) {
            child.start(QCoreApplication::applicationFilePath(), {"--silent-source"});
            check(child.waitForReadyRead(5000) && child.readLine().trimmed() == "ready", "silent source did not start");
            id = static_cast<uint32_t>(child.processId());
        }
        waitFor([&] {
            for (const auto &source : AudioRoutePublisher::listAudioSources()) {
                if (source.processId == id) {
                    info = source;
                    return true;
                }
            }
            return false;
        }, "missing audio session");
    }

    void close() {
        if (child.state() != QProcess::NotRunning) {
            child.write("\n");
            child.waitForFinished(2000);
        }
    }

    ~Source() { close(); }
};

struct Socket {
    std::shared_ptr<rtc::WebSocket> socket;
    std::mutex mutex;
    std::deque<json> messages;

    void send(const json &message) { socket->send(message.dump()); }

    json take(const std::string &field) {
        std::lock_guard lock(mutex);
        auto it = std::find_if(messages.begin(), messages.end(), [&](const json &msg) { return msg.contains(field); });
        if (it == messages.end()) {
            return {};
        }
        auto result = std::move(*it);
        messages.erase(it);
        return result;
    }

    void play(const std::string &viewer) {
        send({{"request", "play"}, {"UUID", viewer}, {"session", viewer + "_session"}});
    }

    json offer(const std::string &viewer) {
        json msg;
        waitFor([&] {
            msg = take("description");
            return !msg.empty();
        }, "no SDP offer for " + viewer);
        check(msg.at("UUID") == viewer, "wrong viewer for SDP offer");
        return msg;
    }
};

struct Server {
    struct Clients {
        std::mutex mutex;
        std::deque<std::shared_ptr<Socket>> pending;
    };
    std::shared_ptr<Clients> clients = std::make_shared<Clients>();
    rtc::WebSocketServer server;

    static rtc::WebSocketServer::Configuration config() {
        rtc::WebSocketServer::Configuration c;
        c.bindAddress = "127.0.0.1";
        c.port = 0;
        return c;
    }

    Server() : server(config()) {
        server.onClient([state = clients](std::shared_ptr<rtc::WebSocket> socket) {
            auto client = std::make_shared<Socket>();
            client->socket = std::move(socket);
            client->socket->onMessage([weak = std::weak_ptr(client)](rtc::message_variant data) {
                if (auto client = weak.lock(); client && std::holds_alternative<std::string>(data)) {
                    std::lock_guard lock(client->mutex);
                    client->messages.push_back(json::parse(std::get<std::string>(data)));
                }
            });
            std::lock_guard lock(state->mutex);
            state->pending.push_back(client);
        });
    }

    std::shared_ptr<Socket> nextClient() {
        std::shared_ptr<Socket> socket;
        waitFor([&] {
            std::lock_guard lock(clients->mutex);
            if (clients->pending.empty()) {
                return false;
            }
            socket = clients->pending.front();
            clients->pending.pop_front();
            return true;
        }, "timed out waiting for a local WebSocket client");
        return socket;
    }

    std::shared_ptr<Socket> accept(const std::string &stream) {
        auto socket = nextClient();
        json seed;
        waitFor([&] { seed = socket->take("request"); return !seed.empty(); }, "route did not publish");
        check(seed.at("request") == "seed" && seed.at("streamID") == stream, "wrong published stream");
        return socket;
    }
};

// A real browser exercises a different DTLS implementation than a second
// libdatachannel peer. Relay only this test stream on the loopback socket.
void exerciseBrowser(bool hardware) {
    Source source(hardware);
    Server server;
    router::app::StartOptions options;
    options.server = "ws://127.0.0.1:" + std::to_string(server.server.port());
    options.password = "false";
    options.streamId = "browser";
    options.iceServers.clear();
    AudioRoutePublisher route;
    check(route.start(source.info, options), "could not start the browser route");
    auto publisher = server.accept("browser");
    std::cout << "VIEWER_PORT=" << server.server.port() << std::endl;
    auto browser = server.nextClient();
    waitFor([&] { return !browser->take("ready").empty(); }, "browser WebSocket did not open");
    publisher->play("viewer");
    browser->send(publisher->offer("viewer"));
    waitFor([&] {
        for (auto field : {"candidate", "description"}) {
            auto message = browser->take(field);
            if (!message.empty()) {
                publisher->send(message);
            }
        }
        auto candidate = publisher->take("candidate");
        if (!candidate.empty()) {
            browser->send(candidate);
        }
        return !browser->take("receivedAudio").empty();
    }, "browser did not receive audio", 20s);
    check(route.viewerCount() == 1, "browser was not counted");
    waitFor([&] {
        const auto stats = route.feedback();
        return stats.reporting == 1 && stats.maxRttMs >= 0;
    }, "no WebRTC receiver report with round-trip time", 12s);
    const auto stats = route.feedback();
    std::cerr << "Receiver feedback: " << stats.maxLossPercent << "% loss, " << stats.maxRttMs << " ms RTT"
              << std::endl;
    publisher->send({{"UUID", "viewer"}, {"bye", true}});
    waitFor([&] { return route.viewerCount() == 0; }, "browser slot was not released");
    check(route.feedback().reporting == 0, "stale stats after browser cleanup");
}

struct Viewer {
    struct Receiver {
        std::atomic<int> packets{0};
        std::atomic<size_t> packetBytes{0};
        std::atomic<int> lastSignalPacket{0};
        std::shared_ptr<rtc::Track> track;
    };
    std::shared_ptr<Receiver> receiver = std::make_shared<Receiver>();
    rtc::PeerConnection pc;

    enum class Request { Play, Restart, RestartBeforeAnswer };

    Viewer(Socket &socket, const std::string &id, Request request = Request::Play) {
        if (request == Request::Restart) {
            socket.send({{"UUID", id}, {"session", "old"}, {"iceRestartRequest", true}});
        } else {
            socket.play(id);
        }
        const auto message = socket.offer(id);
        if (request == Request::RestartBeforeAnswer) {
            socket.send({{"UUID", id}, {"session", "old"}, {"iceRestartRequest", true}});
        }
        pc.onTrack([receiver = receiver](std::shared_ptr<rtc::Track> track) {
            receiver->track = track;
            int error = 0;
            auto decoder = std::shared_ptr<OpusDecoder>(opus_decoder_create(48000, 2, &error), opus_decoder_destroy);
            track->onMessage([weak = std::weak_ptr(receiver), decoder](rtc::message_variant data) {
                auto state = weak.lock();
                if (!state || !decoder || !std::holds_alternative<rtc::binary>(data)) {
                    return;
                }
                const auto &bytes = std::get<rtc::binary>(data);
                if (bytes.size() <= sizeof(rtc::RtpHeader) || rtc::IsRtcp(bytes)) {
                    return;
                }
                const auto *rtp = reinterpret_cast<const rtc::RtpHeader *>(bytes.data());
                if (rtp->payloadType() != 111 || rtp->getSize() >= bytes.size()) {
                    return;
                }
                float pcm[960]{};
                const auto *payload = reinterpret_cast<const unsigned char *>(rtp->getBody());
                if (opus_decode_float(decoder.get(), payload, static_cast<int>(bytes.size() - rtp->getSize()),
                                      pcm, 480, 0) == 480) {
                    state->packetBytes = bytes.size() - rtp->getSize();
                    if (std::any_of(std::begin(pcm), std::end(pcm), [](float v) { return std::abs(v) > 0.0001f; })) {
                        state->lastSignalPacket.store(state->packets.load() + 1);
                    }
                    ++state->packets;
                }
            });
        });
        pc.setRemoteDescription(rtc::Description(message.at("description").at("sdp").get<std::string>(),
                                                  rtc::Description::Type::Offer));
        waitFor([&] { return pc.gatheringState() == rtc::PeerConnection::GatheringState::Complete; },
                "viewer ICE gathering did not complete");
        socket.send({{"UUID", id}, {"session", message.at("session")},
                     {"description", {{"type", "answer"}, {"sdp", std::string(*pc.localDescription())}}}});
        waitFor([&] {
            auto candidate = socket.take("candidate");
            if (!candidate.empty() && candidate.at("UUID") == id) {
                const auto &payload = candidate.at("candidate");
                pc.addRemoteCandidate(rtc::Candidate(payload.at("candidate").get<std::string>(),
                                                     payload.at("sdpMid").get<std::string>()));
            }
            return receiver->packets.load() >= 5;
        }, "viewer did not decode Opus for " + id);
        if (request == Request::RestartBeforeAnswer) {
            check(socket.take("description").empty(), "restart superseded an outstanding offer");
        }
    }
};

void exercise(bool hardware) {
#ifdef VDO_TEST_WASAPI
    const bool hasSignal = false;
#else
    const bool hasSignal = versus::audio::loadTestInput();
#endif
    Source first(hardware);
    Source second(hardware);
    Server server;
    router::app::StartOptions options;
    options.server = "ws://127.0.0.1:" + std::to_string(server.server.port());
    options.password = "false";
    options.streamId = "one";
    options.iceServers.clear();
    options.maxViewers = 1;
    options.answerTimeout = 3s;

    AudioRoutePublisher a;
    AudioRoutePublisher b;
    check(a.start(first.info, options), "first route rejected");
    auto one = server.accept("one");
    options.streamId = "two";
    check(b.start(second.info, options), "second route rejected");
    auto two = server.accept("two");
    two->send({{"request", "alert"}, {"message", "temporary notice"}});
    waitFor([&] { return b.status() == "temporary notice"; }, "notice not shown");
    Viewer continuous(*two, "stable", Viewer::Request::RestartBeforeAnswer);
    waitFor([&] { return b.viewerCount() == 1; }, "connected viewer was not counted");
    std::cout << "PASS: decoded Opus on the second route" << std::endl;

    const auto beforeMix = b.shareLink();
    if (hasSignal) {
        waitFor([&] { return continuous.receiver->lastSignalPacket > 0; }, "no input before mute");
    }
    b.setMix(router::audio::checkedMix(-6, 64, true, true));
    waitFor([&] { return continuous.receiver->packetBytes == 80; }, "muting interrupted 64 kbps delivery");
    const int mutedAt = continuous.receiver->packets;
    waitFor([&] { return continuous.receiver->packets > mutedAt + 30; }, "silent packets stalled");
    check(continuous.receiver->lastSignalPacket <= mutedAt + 10, "audio leaked through mute");
    check(b.levels().peak == 0 && b.levels().rms == 0, "muted route showed output");
    const int resumeAt = continuous.receiver->packets;
    b.setMix(router::audio::checkedMix(0, 128, false, false));
    waitFor([&] { return continuous.receiver->packetBytes == 160; }, "unmute did not restore the track");
    if (hasSignal) {
        waitFor([&] { return continuous.receiver->lastSignalPacket > resumeAt; }, "missing input after unmute");
        std::cout << "PASS: decoded signal, silence during mute and signal after restore" << std::endl;
    }
    b.setMix({});
    waitFor([&] { return continuous.receiver->packetBytes == 240; }, "live bitrate change was ignored");
    check(b.viewerCount() == 1 && b.shareLink() == beforeMix && two->take("description").empty(),
          "changing mix settings renegotiated the viewer");
    std::cout << "PASS: mute and live 64/128/192 kbps changes kept the same viewer and URL" << std::endl;

    one->play("abandoned");
    one->offer("abandoned");
    check(a.viewerCount() == 0, "unanswered offer was counted as a viewer");
    one->play("blocked");
    waitFor([&] { return a.status().find("viewer limit") != std::string::npos; }, "viewer limit was ignored");
    waitFor([&] { return a.status() == "Live"; }, "unanswered offer did not expire");
    one->play("obsolete");
    one->offer("obsolete");
    one->send({{"UUID", "obsolete"}, {"request", "cleanup"}});
    one->play("invalid");
    one->offer("invalid");
    one->send({{"UUID", "invalid"}, {"session", "invalid_session"},
               {"description", {{"type", "answer"}, {"sdp", "bad answer"}}}});
    std::cout << "PASS: abandoned offers expired and cleanup released the viewer slot" << std::endl;

    for (int i = 0; i < 5; ++i) {
        const std::string id = "viewer" + std::to_string(i);
        Viewer viewer(*one, id);
        waitFor([&] { return a.viewerCount() == 1; }, "current viewer missing");
        one->send({{"UUID", id}, {"bye", true}});
        waitFor([&] { return a.viewerCount() == 0; }, "departed viewer retained");
    }
    check(continuous.receiver->packets.load() > 50, "second stream stalled during viewer churn");
    waitFor([&] { return b.status() == "Live"; }, "temporary notice obscured the live status");
    std::cout << "PASS: five viewers connected, decoded and disconnected with a second stream active" << std::endl;

    two->socket->close();
    waitFor([&] { return !b.isLive() && b.isRunning(); }, "second route did not enter recovery");
    const int received = continuous.receiver->packets.load();
    two = server.accept("two");
    check(continuous.receiver->packets.load() > received + 5, "audio stalled during signaling recovery");
    Viewer restarted(*two, "stable", Viewer::Request::Restart);
    waitFor([&] { return b.viewerCount() == 1; }, "ICE restart lost a viewer");
    std::cout << "PASS: audio continued through signaling recovery and ICE restart succeeded" << std::endl;

    one->socket->close();
    waitFor([&] { return !a.isLive() && a.isRunning(); }, "drop did not enter recovery");
    one = server.accept("one");
    one->socket->close();
    one = server.accept("one");
    one->send({{"request", "alert"}, {"message", "streamid-already-published"}});
    waitFor([&] { return !a.isRunning(); }, "collision did not stop the reconnecting route");
    check(!a.isLive() && a.shareLink().empty() && a.lastError() == "streamid-already-published",
          "reconnect overwrote collision state");
    check(b.isLive(), "collision stopped an unrelated stream");
    check(b.viewerCount() == 1, "collision removed an unrelated viewer");
    std::cout << "PASS: repeated signaling drops and a collision on reconnect" << std::endl;

    options.streamId = "one";
    check(a.start(first.info, options), "could not restart first route");
    one = server.accept("one");
    one->send({{"request", "alert"}, {"message", "streamid-already-published"}});
    waitFor([&] { return !a.isRunning(); }, "initial collision did not stop the route");
    check(!a.isLive() && a.lastError() == "streamid-already-published", "startup overwrote collision state");

    options.password.clear();
    check(a.start(first.info, options), "default-password route rejected");
    one = server.accept("one808d64");
    waitFor([&] { return a.isLive(); }, "default-password route did not go live");
    const auto link = a.shareLink();
    one->socket->close();
    one = server.accept("one808d64");
    waitFor([&] { return a.isLive(); }, "default-password route did not recover");
    check(!link.empty() && link == a.shareLink(), "view URL changed during reconnect");
    std::cout << "PASS: default-password reconnect preserves stream ID and link" << std::endl;

    if (hardware) {
        a.stop();
        second.close();
        waitFor([&] { return !b.isRunning(); }, "source exit did not stop the route");
        check(!b.isLive() && b.lastError().find("source ended") != std::string::npos, "source exit was not reported");
        std::cout << "PASS: Windows process exit stopped capture" << std::endl;
    } else {
        two->socket->close();
        waitFor([&] { return !b.isLive(); }, "drop on second route was missed");
        const auto start = std::chrono::steady_clock::now();
        b.stop();
        check(std::chrono::steady_clock::now() - start < 1s, "Stop waited through reconnect backoff");
#ifndef VDO_TEST_WASAPI
        one->socket->close();
        waitFor([&] { return !a.isLive(); }, "failed to enter reconnect before capture loss");
        versus::audio::failTestCapture();
        waitFor([&] { return !a.isRunning(); }, "capture failure did not stop recovery");
        check(a.lastError() == "Audio capture stopped.", "signaling status hid a capture failure");
#endif
    }
    std::cout << "PASS: startup collision and clean shutdown" << std::endl;
}
}  // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        if (app.arguments().contains("--silent-source")) {
            return silentSource();
        }
#ifdef VDO_TEST_WASAPI
        constexpr bool hardware = true;
#else
        constexpr bool hardware = false;
#endif
        if (app.arguments().contains("--browser")) {
            exerciseBrowser(hardware);
        } else {
            exercise(hardware);
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << std::endl;
        return 1;
    }
}
