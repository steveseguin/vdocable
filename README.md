# VDO Cable

VDO Cable is a Windows standalone app for routing multiple application audio sources into separate VDO.Ninja streams. It captures app audio with WASAPI process loopback, gives each route its own websocket + WebRTC publisher, and ships with fixed release asset names for GitHub Pages and `releases/latest/download/...` links.

Project entry points:

- Native app: `audio-router/native-qt/`
- Release scripts: `audio-router/native-qt/qa/`
- Marketing site: `docs/`
- Docs E2E checks: `tests/docs/`

Local workflows:

```powershell
cmake -S audio-router/native-qt -B audio-router/native-qt/build-local -G "Visual Studio 17 2022" -A x64 -DVDO_CABLE_BUILD_TESTS=ON
cmake --build audio-router/native-qt/build-local --config Release --target vdocable vdocable_logic_test vdocable_audio_test vdocable_ui_test vdocable_stream_test
ctest --test-dir audio-router/native-qt/build-local -C Release --output-on-failure
powershell -NoProfile -ExecutionPolicy Bypass -File .\audio-router\native-qt\qa\run-fast-gate.ps1 -BuildDir build-local -Configuration Release
powershell -NoProfile -ExecutionPolicy Bypass -File .\audio-router\native-qt\qa\run-stability-gate.ps1 -BuildDir build-local -Configuration Release -Iterations 3
```

## Live mixer

- Press **Ctrl+F** to find an application by name, executable or process ID. **Compact mixer** hides the setup fields while keeping live controls and links available.
- Adjust **Gain** from −60 to +18 dB without changing Windows playback. **Reset** returns to 0 dB. For one-sided audio, **Mono** sends the average of both channels to both ears.
- **Mute** sends silence while keeping viewers connected. **Ctrl+Shift+M** mutes every route. Pressing it again keeps everything muted. **Restore Mix** restores the individual mute choices. Enable the shortcut in other apps under Publisher Defaults if needed.
- Gain, mute, mono, per-viewer Opus bitrate and the master mute setting persist across launches. New routes start at 0 dB, stereo and 192 kbps. A master mute also covers newly added routes.
- The output meter shows RMS and peak in dBFS. If a clip warning appears, reduce gain. When muted, the meter still indicates whether the source is active.
- Connected viewers can report loss and round-trip time. The route shows the highest recent value for each. **Awaiting stats** means no recent report. **Copy Diagnostics** copies a local summary without links, names, passwords, room or stream IDs.

See the [mixer review](audio-router/native-qt/MIXER-REVIEW.md) for the comparison and user feedback behind these controls.

## Route safety and signaling

- The app checks the saved process ID and executable before capture. When that process exits, its route stops. To reuse the same link after an app restart, select the new process under **Sources**, click **Replace Source** on the stopped route, then click **Start**. The stream ID, room, password and label stay in place.
- Each live route shows how many viewers have an open audio track. Unanswered requests expire and release their viewer slots.
- Links containing a custom password stay hidden on screen. **Hold to Show** reveals the link for up to ten seconds. **Copy Link** includes the password, and **Open** sends the full link to your browser.
- Start All leaves live routes connected.
- The UI blocks duplicate local Stream IDs based on the effective published ID, including password/salt hashing behavior.
- Server collision alerts such as `streamid-already-published` stop the affected route and surface a warning.
- WebSocket pinging is disabled and reconnect attempts use capped backoff to avoid hammering the signaling server.

Docs and release operations:

- GitHub Pages entry page: `docs/index.html`
- Release playbook: `docs/RELEASES.md`
- Stable download aliases:
  - `https://github.com/steveseguin/vdocable/releases/latest/download/vdocable-setup.exe`
  - `https://github.com/steveseguin/vdocable/releases/latest/download/vdocable-portable.exe`
  - `https://github.com/steveseguin/vdocable/releases/latest/download/vdocable-win64.zip`
