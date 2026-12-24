// Deterministic Windows capture substitute for headless CI. The opt-in
// vdocable_wasapi_test links the real Game Capture implementation instead.
#include "versus/audio/window_audio_capture_core.h"

#include <windows.h>
#include <chrono>

namespace versus::audio {

static std::atomic<bool> captureFailed{false};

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
        while (capturing_.load() && !captureFailed.load()) {
            StreamChunk chunk;
            chunk.sampleRate = 44100;
            chunk.channels = 1;
            chunk.samples.resize(441);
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
