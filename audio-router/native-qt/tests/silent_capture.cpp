// Capture substitute for headless CI. The opt-in vdocable_wasapi_test
// links the real Game Capture implementation instead.
#include "versus/audio/window_audio_capture_core.h"

#include <windows.h>
#include <chrono>
#include <QFile>
#include <QtEndian>

namespace versus::audio {

static std::atomic<bool> captureFailed{false};
static std::vector<float> input;

// Reuse the local Windows navigation click as a non-silent input when
// available. Nothing is played, downloaded or packaged. Server images
// without the Windows sounds still exercise the transport with silence.
bool loadTestInput() {
    QFile file(qEnvironmentVariable("SystemRoot") + "/Media/Windows Navigation Start.wav");
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto wav = file.read(256 * 1024);
    const auto *p = wav.constData();
    if (wav.size() < 48 || !wav.startsWith("RIFF") || wav.mid(8, 8) != "WAVEfmt " ||
        qFromLittleEndian<quint16>(p + 20) != 1 || qFromLittleEndian<quint16>(p + 22) != 2 ||
        qFromLittleEndian<quint32>(p + 24) != 44100 || qFromLittleEndian<quint16>(p + 34) != 16 ||
        wav.mid(36, 4) != "data") {
        return false;
    }
    const auto bytes = qFromLittleEndian<quint32>(p + 40);
    if (bytes > wav.size() - 44 || bytes % 4 != 0) {
        return false;
    }
    for (unsigned i = 0; i < bytes; i += 4) {
        input.push_back(qFromLittleEndian<qint16>(p + 44 + i) / 32768.0f);
    }
    return !input.empty();
}

void failTestCapture() { captureFailed.store(true); }

WindowAudioCaptureCore::WindowAudioCaptureCore() = default;
WindowAudioCaptureCore::~WindowAudioCaptureCore() { StopCapture(); }

std::vector<AudioSessionInfo> WindowAudioCaptureCore::GetAudioSessions() {
    AudioSessionInfo source;
    source.processId = GetCurrentProcessId();
    source.executableName = "fixture.exe";
    source.active = true;
    return {source};
}

CaptureResult WindowAudioCaptureCore::StartStreamCapture(uint32_t, StreamCallback callback, uint32_t) {
    capturing_.store(true);
    captureThread_ = std::thread([this, callback = std::move(callback)] {
        size_t offset = 0;
        while (capturing_.load() && !captureFailed.load()) {
            StreamChunk chunk;
            chunk.sampleRate = 44100;
            chunk.channels = 1;
            chunk.samples.resize(441);
            if (!input.empty()) {
                for (auto &sample : chunk.samples) {
                    sample = input[offset++ % input.size()];
                }
            }
            callback(std::move(chunk));
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        capturing_.store(false);
    });
    CaptureResult result;
    result.success = true;
    result.sampleRate = 44100;
    result.channels = 1;
    return result;
}

bool WindowAudioCaptureCore::IsCapturing() const { return capturing_.load(); }

void WindowAudioCaptureCore::StopCapture() {
    capturing_.store(false);
    if (captureThread_.joinable()) {
        captureThread_.join();
    }
}

}  // namespace versus::audio
