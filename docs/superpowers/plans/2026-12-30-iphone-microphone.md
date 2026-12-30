# iPhone microphone implementation plan

> **For agentic workers:** execute with superpowers:executing-plans, task by task.

**Goal:** the iPhone's microphone reaches Discord and other apps through VB-CABLE.

**Architecture:** the iPhone app sends 48 kHz mono 16-bit sound as message type 4 while the PC asks
for it (`'A'`). The engine buffers it briefly and plays it into VB-CABLE on its own WASAPI thread.
The desktop app gets a Microphone page.

**Tech stack:** Swift/AVFoundation, C++20/WASAPI, C#/WPF.

**Spec:** [docs/superpowers/specs/2026-12-30-iphone-microphone-design.md](../specs/2026-12-30-iphone-microphone-design.md)

## Global constraints

- Off by default; nothing changes while it is off.
- Play only into an output whose adapter name contains `VB-Audio Virtual Cable`.
- Ask the iPhone (`'A' 0x81`) only while the setting is on and the cable is there.
- Type 4: 48 kHz mono signed 16-bit little-endian; empty = not allowed on the iPhone.
- `'A'` is the last command sent on every connection.

## Review focus

- Sound arrives in bursts: skip ahead, don't fall behind (AudioBufferTest).
- Sound runs dry: silence, then buffer again (AudioBufferTest).
- Odd-sized or huge message: no crash, no noise (AudioBufferTest).
- Muted: silence, and a level of 0 (AudioBufferTest).
- VB-CABLE missing: say so, and don't record on the iPhone (PictureTest).

### Task 1: Sound buffer

**Files:** create `windows/engine/AudioBuffer.h`, `windows/tools/AudioBufferTest.cpp`; modify `windows/CMakeLists.txt`

**Produces:** `class AudioBuffer { void Push(const uint8_t* data, size_t bytes); void Pull(int16_t* out, size_t frames); void SetMuted(bool); void Clear(); float Level(); size_t Buffered() const; }`
with `StartFrames = 1920` (40 ms) and `MaxFrames = 7200` (150 ms). Thread-safe.

- [ ] Test: silent until 1920 frames are there; order kept; dry = silence and buffer again; more than
  7200 drops the oldest down to 1920; odd last byte ignored; mute gives zeros and level 0
- [ ] See it fail, implement, see it pass, commit

### Task 2: Engine

**Files:** create `windows/engine/MicOutput.h/.cpp`; modify `Engine.cpp`, `VelvetEngine.h`, `CMakeLists.txt`, `tools/PictureTest.cpp`, `tools/FakePhone.cpp`

**Produces:** `VELVET_SetMicrophone(BOOL enabled, BOOL muted)`, `VELVET_GetMicrophone(VELVET_MIC*)`,
`struct VELVET_MIC { int32_t state; float level; }`, states `OFF 0, NO_CABLE 1, WAITING 2, NOT_ALLOWED 3, ON 4`

- [ ] Test (PictureTest): `'A' 0x80` last on connect; enabling with no cable reports NO_CABLE and
  sends nothing; with a cable sends `'A' 0x81`
- [ ] FakePhone: on `'A' 0x81` send a 440 Hz tone as type 4; `--no-mic` sends an empty type 4
- [ ] Implement, run all tests, commit

### Task 3: iPhone app

**Files:** modify `StreamServer.swift`, `CameraController.swift`, `ContentView.swift`, `Info.plist`

- [ ] `NSMicrophoneUsageDescription`; command `'A'`; `send(audio: Data)`, dropped when more than 10 are unsent
- [ ] Audio input/output in the capture session only while asked; keep it when switching cameras; off on disconnect
- [ ] "Mic" label on the status card; commit. CI builds it.

### Task 4: Desktop app

**Files:** create `Pages/MicrophonePage.xaml(.cs)`; modify `Engine.cs`, `Settings.cs`, `AppController.cs`, `SettingsWindow.xaml`

- [ ] Settings `UseMicrophone`, `MuteMicrophone` (both false); toggle, mute, meter, status line, "Get VB-CABLE" button; commit

### Task 5: Docs

- [ ] Protocol, limits and how-to in README, GUIDE, HOW-IT-WORKS; commit
