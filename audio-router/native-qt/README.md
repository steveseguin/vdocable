# VDO Cable Native Qt

Windows standalone app for routing multiple application audio sources to separate VDO.Ninja stream IDs.

## Scope

- Audio-only v1
- One selected Windows process per route
- One websocket signaling connection per route
- One WebRTC audio track per connected viewer
- Multiple routes can run at the same time

This is not a virtual audio driver. It uses WASAPI process loopback to target the "publish app audio as separate VDO.Ninja feeds" workflow directly.

## Build

Prerequisites:

- Visual Studio 2022 with C++
- CMake 3.24+
- Qt 6 Widgets
- A Game Capture checkout beside this repository or under `game-capture/`. For another location, pass `-DVDO_CABLE_GAME_CAPTURE_ROOT=<path-to-native-qt>` to CMake.

```powershell
cmake -S . -B build-local -G "Visual Studio 17 2022" -A x64 -DVDO_CABLE_BUILD_TESTS=ON
cmake --build build-local --config Release --target vdocable vdocable_logic_test vdocable_audio_test vdocable_ui_test vdocable_preset_test vdocable_stream_test
ctest --test-dir build-local -C Release --output-on-failure
```

## QA and packaging

Use `vdocable.exe --temporary` for an interactive check without modifying saved settings. [Route presets](../../README.md#route-presets) explains how to switch setups and recall levels while streaming. CTest exercises preset selection, Windows password migration, missing sources, cancellation, nested mute shortcuts, live recall and an isolated launch. Native registry checks use a separate application ID on the hosted Windows runner.

CTest runs a local signaling server and two routes with simulated 44.1 kHz mono input. Real WebRTC receivers decode the Opus packets. Where available, the test uses the local Windows navigation click in memory to verify signal before and after mute and silence during mute. Otherwise it uses silence and checks packet continuity. The tests also exercise live bitrate changes, viewer limits, disconnects, collisions and recovery without contacting a public signaling or STUN server.

On a Windows PC with a working audio output, run the same checks with WASAPI process loopback. This test starts two silent child processes and verifies that closing a source ends its route. Include the Qt runtime directory in `PATH`.

```powershell
cmake --build build-local --config Release --target vdocable_wasapi_test
.\build-local\bin\Release\vdocable_wasapi_test.exe
```

After running `npm ci` at the repository root, run the browser check from this directory. It launches Microsoft Edge with a temporary profile and checks for incoming Opus audio and receiver feedback. Use `vdocable_wasapi_test.exe` in place of `vdocable_stream_test.exe` to include real Windows capture.

```powershell
$env:VDO_TEST_PUBLISHER = (Resolve-Path .\build-local\bin\Release\vdocable_stream_test.exe).Path
node --test .\tests\browser.test.js
```

To verify the unsigned downloads, run the packaging checks below.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\qa\run-fast-gate.ps1 -BuildDir build-local -Configuration Release
powershell -NoProfile -ExecutionPolicy Bypass -File .\qa\build-release.ps1 -BuildDir build-local -Configuration Release -SkipCodeSigning -SkipVirusTotal
```

The fast gate now verifies two launch paths:

- build-tree smoke launch with Qt on `PATH`
- packaged `dist/.../vdocable.exe` launch with a minimal system `PATH`

The packaged launch checks for missing CRT and Qt support DLLs. Smoke launches leave the user's saved routes untouched. With 7-Zip and NSIS installed, the gate also extracts all three downloads and compares each staged file and stable alias byte for byte.

The local packaging example uses the CMake project version and creates unsigned downloads for testing. The hosted CI job also installs, upgrades and removes the unsigned build on a disposable Windows runner.

CI and release workflows use the same pinned Game Capture commit. Update their references together. Both the release workflow and the local publishing script require the CMake version and check that any existing remote tag points to the commit being built. See the [release playbook](../../docs/RELEASES.md) for signed publication.

Release outputs land in `dist/` with these stable aliases:

- `vdocable-setup.exe`
- `vdocable-portable.exe`
- `vdocable-win64.zip`
