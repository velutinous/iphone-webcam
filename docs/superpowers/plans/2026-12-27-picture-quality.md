# Picture Quality Implementation Plan

**Goal:** control the iPhone camera's compression, exposure, colour, focus and lens from the PC app.

**Architecture:** the PC engine sends one new command holding all picture settings, on connect and on
every change. The iPhone app parses it and applies it to the encoder and capture device.

**Tech Stack:** Swift/AVFoundation/VideoToolbox, C++20 engine, C#/WPF.

**Spec:** ../specs/2026-12-27-picture-quality-design.md

## Global Constraints

- Command: `'Q'` + 6 bytes, each `0x80 | value`, so no payload byte can be mistaken for `'K'` or `'F'`
  by an older iPhone app (which skips unknown bytes one at a time).
- Bytes: quality 0-2, brightness 0-100 (50 = neutral), lock brightness 0/1,
  warmth 0 = automatic or 1-101 = 0-100, lock focus 0/1, lens 0-2.
- Bits per pixel: Standard 0.12, High 0.24, Maximum 0.40. Brightness: +/-2 EV. Warmth: 3000-8000 K.

## Review Focus

- Older iPhone app: payload never contains `'K'`/`'F'` (PictureTest).
- Out-of-range settings (edited settings file): clamped (PictureTest).
- Reconnect: settings are sent again (PictureTest).
- Brightness changed while locked: unlock, settle, lock again (on the phone).
- Lens missing: falls back to Main (on the phone).

## Tasks

- [ ] 1. Engine: `IPWC_SetPicture(const IPWC_PICTURE*)`, test `windows/tools/PictureTest.cpp`
- [ ] 2. iPhone: `PictureSettings.swift`, `StreamServer.onPictureRequested`,
      `CameraController.setPicture`, `H264Encoder.setBitsPerPixel`
- [ ] 3. Desktop: settings, `AppController.ApplyPicture/ResetPicture`, "Picture quality" panel
- [ ] 4. CI builds both apps; install and test with a real phone
