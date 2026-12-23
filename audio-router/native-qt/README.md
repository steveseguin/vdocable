# VDO Cable Native Qt

Windows standalone app for routing multiple application audio sources to separate VDO.Ninja stream IDs.

## Scope

- Audio-only v1
- One selected Windows process per route
- One websocket signaling connection per route
- One WebRTC publisher with one audio track per route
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
cmake --build build-local --config Release --target vdocable vdocable_logic_test vdocable_ui_test
ctest --test-dir build-local -C Release --output-on-failure
```

## QA and packaging

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\qa\run-fast-gate.ps1 -BuildDir build-local -Configuration Release
powershell -NoProfile -ExecutionPolicy Bypass -File .\qa\build-release.ps1 -BuildDir build-local -Configuration Release -SkipCodeSigning -SkipVirusTotal
```

The fast gate now verifies two launch paths:

- build-tree smoke launch with Qt on `PATH`
- packaged `dist/.../vdocable.exe` launch with a minimal system `PATH`

The packaged launch checks for missing CRT and Qt support DLLs. Smoke launches leave the user's saved routes untouched. With 7-Zip and NSIS installed, the gate also extracts all three downloads and compares each staged file and stable alias byte for byte.

The local packaging example uses the CMake project version and creates unsigned downloads for testing. See the [release playbook](../../docs/RELEASES.md) for signed publication.

Release outputs land in `dist/` with these stable aliases:

- `vdocable-setup.exe`
- `vdocable-portable.exe`
- `vdocable-win64.zip`
