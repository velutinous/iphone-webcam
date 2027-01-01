# Normal webcams: design

**Status:** approved on 1 January 2027. Planned for Velvet 2.5.0.

**Why:** people without an iPhone, or who don't want Developer Mode, a second Apple ID and the 7-day
renewal, can use Velvet by installing only the Windows app.

**Decided by the owner:** webcams get all the effects in the same release, not in a later one. Everything
else below is our proposal.

## What the user sees

- The device list also shows the PC's webcams, after the iPhones and "iPhone on the cable". Picking one
  works like picking an iPhone. Other apps still use the "Velvet" camera.
- All effects work: frames, overlays, filters, colours, mirror, rotate, badge, retouch, auto framing,
  "Frame me", background pictures, blur and studio light.
- With a webcam, the picture controls that the iPhone's camera carries out (quality, brightness, warmth,
  focus, tap to focus, lens) are hidden. The Microphone page says it needs an iPhone.
- Texts that assume an iPhone ("No iPhone connected", "The iPhone currently sends…", tray, Devices page,
  Help) fit both.

## Goals

- A webcam that Windows' own Camera app can show also works in Velvet.
- At 1080p30 with a background, blur or light on, the development PC (Snapdragon, ARM64) keeps at least
  28 pictures a second, and finding the person takes at most 15 ms per picture.
- With an iPhone, everything works exactly as before.

**Non-goals:** the webcam's own brightness, focus or zoom controls; a webcam's microphone (apps can pick
it directly); two cameras at once; network cameras; running on the NPU.

**Anti-goals:** showing the room while a background or blur is on; switching on a webcam that the user
never picked; sending pictures anywhere.

## Rules

**Choosing and connecting**

- Velvet never opens a webcam before the user has picked it. The first-run shortcut that connects to the
  first iPhone stays for iPhones only.
- A picked webcam is remembered and opened at the next start, under the same settings as an iPhone
  (`ConnectOnStartup`, `AutoReconnect`).
- It is remembered by its Windows device ID. If that ID is gone (another USB port) and exactly one webcam
  has the same name, that one is used. Not if two with that name were ever seen together: then only the ID
  counts, as the one that's left may be the other one.
- Left out of the list: Velvet's own camera and infrared cameras. Other virtual cameras are listed.
- The webcam stays on while it is connected, also when Velvet is in the tray. Disconnect switches it off.
- The list follows plugging and unplugging within about 3 seconds, without opening any webcam.

**Size and speed**

- The chosen camera format stays what Velvet offers to other apps. From the webcam, take in this order:
  1. at least 24 pictures a second, if it has any such format
  2. the output's shape (16:9), if it has one of at least 1280x720; otherwise any shape
  3. the smallest size that is at least the capture size, otherwise the largest
  4. the lowest speed that is at least the chosen one, otherwise the highest
  5. uncompressed before MJPEG
- Other shapes get black bars, as portrait pictures do today. Smaller pictures are scaled up, and the
  format button's tooltip says what the webcam really sends.
- Changing the format in Velvet reopens the webcam if another of its formats now fits better.
- Colours must be right for both full-range MJPEG and limited-range video. The effects expect NV12,
  BT.709, limited range.

**Hiding the room**

- With a background or blur, an outline is only ever used with the picture it was made from.
- Background picture on, but no outline for a picture: only the background is shown, as today.
- Blur on, but no outline: the whole picture is blurred.
- Graphics effects not available, and background or blur on: black picture, as today for backgrounds.
- If the person finder is slower than the webcam, pictures are skipped while a background or blur is on, and
  never queue up: always take the newest. Below 20 pictures a second for 10 seconds, the app says that this PC
  is too slow for the effect and suggests 720p or switching it off. It switches nothing off by itself.
- Studio light alone hides nothing, so it keeps today's rule: a missing outline may be replaced by the last
  one for up to 15 pictures, and no picture is skipped for it.
- If the person finder can't start at all, the rules above hold and the app says so, in the place where it
  now says that the iPhone app is too old.

**Problems the user is told about,** each with a retry every few seconds, as for an iPhone:

| Situation | Message |
|---|---|
| Unplugged | "<name> isn't plugged in." |
| Another app has it | "<name> is being used by another app. Close that app, or turn its camera off." |
| Blocked by Windows | "Windows doesn't let apps use the camera. Turn it on in Settings, Privacy & security, Camera." |
| No picture for 5 seconds | "<name> stopped sending a picture." |
| No usable format | "Velvet can't use the picture from <name>." |

## How it works

- **Engine, input.** The per-picture work in `Engine::Stream` (framing, effects, output) moves into a class
  of its own. The iPhone connection and the new webcam reader both feed it. The webcam reader uses Media
  Foundation's source reader on the shared `GpuDevice`, and falls back to system memory if that fails.
- **Engine, API.** Device IDs are longer than the 64 characters of `VELVET_DEVICE::address`, so webcams get
  calls of their own: one that lists them (name and ID) and one that connects to one. `VELVET_STATUS::reserved`
  becomes the kind of source: 0 = iPhone, 1 = webcam. The struct keeps its size.
- **Faces.** Windows' built-in `Windows.Media.FaceAnalysis.FaceDetector`, on its own thread, about 6 times
  a second, like the iPhone. Its results take the same path as the iPhone's. It is there and accepts NV12 on
  the development PC. Where `IsSupported` is false, auto framing is off with a short reason, and retouch
  works on all skin-coloured areas, as it already does without face data.
- **People.** MediaPipe Selfie Segmentation, landscape version (256x144), on the processor through ONNX
  Runtime. It fills the existing `Outline`, so backgrounds and light work without new drawing code. It only
  runs while background, blur or light is on. A little smoothing over time is fine as long as it never makes
  the person's outline lag visibly.
- **Blur.** New in the graphics card's shader, for webcams only; the iPhone keeps doing its own. It should
  look like the iPhone's: made from a quarter-size copy, with a radius of (0.004 + 0.036 x strength / 100) of
  the picture height. It moves and zooms with the picture, and the person's colours must not glow into it.
- **Settings.** One new value, the ID of the last webcam (empty = the last device was an iPhone). Effects
  are shared between iPhone and webcam, and the hidden iPhone settings are kept.

**Added to the download:** ONNX Runtime (MIT; the official package for x64 and ARM64, pinned to one version,
fetched by the build and checked against a fixed checksum) and the model (Apache 2.0, under 1 MB, kept in the
repository with its licence). Google publishes the model for another program, so we use a ready-made ONNX copy
under the same licence and note where it came from and its checksum. If there is no landscape copy, use the
square 256x256 one. Both licences go into the installer. The installer's growth is measured and
reported before release.

## Approaches

1. **Webcam first, person finding in a later release.** Sooner and less risky, but blur, backgrounds, light
   and auto framing would be greyed out at first. This was our recommendation.
2. **Everything at once (chosen by the owner).** Webcams are complete from the first day. It takes longer,
   and more new parts arrive together.

For finding people we also looked at:

- **Windows' built-in machine learning:** nothing to add to the download, but how well it runs the model
  depends on the Windows version.
- **The graphics card instead of the processor:** faster, but it depends on each PC's driver.
- **Windows Studio Effects:** only on some newer PCs.

## Order of work

1. **Measure first,** with freely licensed pictures and a short video of people, no camera needed. Time the
   whole step (fetching the small picture, the model, making the outline) over 1,000 pictures: the middle value
   must be at most 15 ms and 95 of 100 at most 25 ms, with a 1080p video playing at the same time. Show the
   owner the cut-out results over a background; the owner judges the edges. If either fails, stop and ask the
   owner before building the rest.
2. Move the per-picture work into its own class, with no change for the iPhone.
3. Webcam list, reader, and format choice.
4. Faces, people, blur.
5. The app: list, hidden controls, texts, messages.
6. README, GUIDE, HOW-IT-WORKS, PRIVACY, About page, release notes.

## Checks

- All existing tests pass, and FakePhone still streams.
- Automatic tests: the format choice from lists of formats; finding a remembered webcam by ID and name; an
  outline from a picture of a person whose licence allows it; blur with and without an outline, including
  that no sharp part of the room is left; skipped pictures never use another picture's outline.
- By hand with the built-in HP 5MP Camera: every effect, 1080p30 for 10 minutes, another app holding the
  camera, camera access switched off in Windows, sleep and wake, starting with Windows. The owner is asked
  before its light first comes on.
- By hand with at least one USB webcam, including unplugging it, before release.
- By hand on an ordinary Intel or AMD PC, before release: the speed with a background on, and every effect.
  Most users have one, and the development PC isn't one.
- Long tests start at 2 minutes and only then go to 10. If the development PC turns off or the graphics driver
  restarts, stop testing and tell the owner.
- With the iPhone once more, before release.

**Left to the builder:** class and function names, threading, the smoothing, how the blur avoids the
person's colours, and the exact wording of texts not given here.
