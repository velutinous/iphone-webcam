# Velvet

[![Build](https://github.com/velutinous/iphone-webcam/actions/workflows/build.yml/badge.svg)](https://github.com/velutinous/iphone-webcam/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)

Use your iPhone as a **4K webcam** (or 1080p/720p at 60 fps) for Windows 11 over Wi-Fi or a USB cable. Free, open source, and no subscription.
No iPhone at hand? Velvet also works with [the webcam you already have](#use-a-normal-webcam), and gives it the same backgrounds, light, filters and overlays.

The iPhone streams H.264 video to a desktop app that feeds a virtual camera called **Velvet**, which you can pick in Zoom, Teams, Google Meet, OBS, Discord, the Windows Camera app, …

**New here? Follow the [step-by-step guide](docs/GUIDE.md).** Questions: [dev@noface.cc](mailto:dev@noface.cc?subject=Velvet). Velvet is free.

![Velvet on a PC, showing a live 4K picture from an iPhone](docs/images/velvet-live.png)

## Why Velvet exists

You already own one of the best cameras there is. Using it as a webcam shouldn't need a monthly subscription, and neither should 4K, filters, a new background or a "Be right back" screen.

So Velvet has no subscription, no paid version, no account and no ads. A small Velvet badge in the corner of your picture helps other people find it; you can turn it off with one click, for free. The code is open, so anyone can check it, improve it or keep it going.

**If Velvet saves you a subscription, please give it a star ⭐.** It costs nothing and helps other people find it.

Curious how it works? Read [the full explanation](docs/HOW-IT-WORKS.md).

Based on [liamniou/iphone-webcam](https://github.com/liamniou/iphone-webcam), which most of the code comes from. Velvet adds picture quality controls, a 4K → 1080p mode, a USB cable connection, saved looks, background blur and pictures, studio light, overlays, colour filters and colour grading files.

- Works with an **iPhone** or any **normal webcam**
- **Picture quality** controls for the iPhone camera: data rate, lens, brightness, colour warmth, and exposure/focus locks
- Choose the resolution: **4K 30 fps, 1080p 60/30 fps or 720p 60/30 fps** — or **4K → 1080p**, which films in 4K for apps that only take 1080p
- **Auto-framing** follows your face (like Center Stage), or **Frame me** zooms in once on demand and keeps that framing
- **Retouch**: reduce facial redness and smooth skin — applied only to skin on your face
- **Overlays** on top of your picture: photos and logos, GIFs, text, a name tag, a clock, a countdown, a frame, an animated frame (fire, neon, lightning and more), and a one-click **Be right back** screen
- **Backgrounds**: blur the room, or replace it with a built-in scene or your own picture, in every app
- **Studio light** that shines on you, not on the room
- **Colour filters** and your own **colour grading files** (`.cube` LUTs), at every size including 4K, plus contrast, saturation and vignette
- **Looks**: save your picture settings under a name and switch in one click
- GPU-accelerated decoding and effects, low latency, automatic discovery and reconnection
- Desktop app with live preview, status, mirror/rotate, system tray (*Close to tray*) and *Start with Windows*
- Builds for **Windows x64** and **Windows ARM64**

## Requirements

- **Windows 11** (x64 or ARM64). The virtual camera API doesn't exist on Windows 10.
- A **webcam**, or an iPhone. The rest of this list is only for the iPhone.
- **iPhone** with iOS 16 or later. 4K needs an iPhone 6s or newer (back camera) / iPhone 11 or newer (front camera), 60 fps an iPhone 6s or newer; if the camera can't do the chosen format, the iPhone sends the closest one it supports.
- PC and iPhone on the **same Wi-Fi network** (5 GHz recommended; the PC may be on Ethernet), or a [USB cable](#use-a-usb-cable).
- A **separate, free Apple ID** to install the iPhone app. We recommend not using your main one.

## Install on Windows

1. Open the [latest release](https://github.com/velutinous/iphone-webcam/releases/latest) and download the setup for your PC:
   - `Velvet-Setup-<version>-x64.exe` for Intel/AMD PCs (most PCs)
   - `Velvet-Setup-<version>-arm64.exe` for ARM PCs (Snapdragon, e.g. Surface Pro 11, Copilot+ PCs)

   Not sure? *Settings → System → About → System type* says "x64-based" or "ARM-based".
2. Run it. The installer isn't code-signed, so if SmartScreen shows *"Windows protected your PC"*, click **More info → Run anyway**. Approve the administrator prompt (needed to register the virtual camera).
3. Start **Velvet** from the Start menu.

Nothing else is needed — the .NET runtime is included. To uninstall, use *Settings → Apps → Installed apps → Velvet*.

<details>
<summary>Install without the setup program (.zip)</summary>

Download `Velvet-<version>-<arch>.zip`, extract it, then in an **administrator** PowerShell inside the extracted folder:

```powershell
powershell -ExecutionPolicy Bypass -File .\install.ps1     # copies to Program Files, registers the camera, adds a Start menu shortcut
powershell -ExecutionPolicy Bypass -File .\uninstall.ps1   # removes it again
```
</details>

## Use a normal webcam

1. [Install Velvet on Windows](#install-on-windows). You don't need an iPhone, iTunes or an Apple ID.
2. Pick your webcam from the **Device** list. Its light comes on now, not before.
3. In your video app choose the camera **Velvet**, not the webcam itself. Most webcams can only be used by one app at a time.

Backgrounds, blur, studio light, framing, retouch, filters and overlays all work. With an iPhone the phone finds you in the picture; with a webcam your PC does, so nothing goes online here either. If that makes the picture jerky, Velvet tells you; choose 720p or turn the background effect off.

Only for the iPhone: the picture quality controls (lens, focus, brightness) and the microphone. For a webcam's own microphone, pick it directly in your video app. Webcams that only offer formats Windows can't open without an extra, such as HEVC, and infrared cameras for signing in aren't used.

## Install on iPhone

Apple only allows App Store apps to be installed freely, so the app is *sideloaded*: you sign it with an Apple ID.
With a free Apple ID the installation is valid for **7 days**; after that, simply sideload it again (your settings stay).

> **Use a separate, free Apple ID for this, not your main one.** The install tool has to sign in to Apple, and Apple sometimes locks an account when a sign-in looks unusual. Stay signed in to iCloud on the iPhone with your normal Apple ID. [How to make one](docs/GUIDE.md#make-a-separate-apple-id)

### The easiest way: iloader (no Mac needed)

1. On your PC, install **iTunes** and [**iloader**](https://iloader.app), which is free and open source. Download iloader only from its own site or GitHub page.
2. Download `Velvet-<version>-unsigned.ipa` from the [latest release](https://github.com/velutinous/iphone-webcam/releases/latest).
3. Plug in the iPhone, unlock it and tap **Trust**.
4. In iloader, sign in with your separate Apple ID, select your iPhone, click **Import IPA** and choose the Velvet file.
5. On the iPhone, trust your Apple ID in *Settings → General → VPN & Device Management*, then turn on *Settings → Privacy & Security → Developer Mode*.
6. Open **Velvet** and allow **Camera** and **Local Network**.

**[The guide](docs/GUIDE.md#2-install-velvet-on-your-iphone) explains every step and what to do if one goes wrong.**

### Other ways

*Sideloadly* also does a one-off install; *AltStore* takes a bit longer to set up but renews the app automatically, so you don't have to reinstall it every week.

### Option A — from Windows with Sideloadly (no Mac needed)

1. Download `Velvet-<version>-unsigned.ipa` from the [latest release](https://github.com/velutinous/iphone-webcam/releases/latest).
2. Install **iTunes** and **iCloud** for Windows from Apple's direct download links — *not* the Microsoft Store versions (Sideloadly needs the drivers and Apple ID components they install). If you have the Microsoft Store versions, uninstall them first.
   - iTunes (64-bit): <https://www.apple.com/itunes/download/win64>
   - iCloud: <https://updates.cdn-apple.com/2020/windows/001-39935-20200911-1A70AA56-F448-11EA-8CC0-99D41950005E/iCloudSetup.exe>
     (iCloud 7.x — Apple's last standalone installer; newer versions are only in the Microsoft Store. You don't need to sign in to iCloud.)

   Restart the PC after installing both.
3. Install [Sideloadly](https://sideloadly.io/) and start it.
4. Connect the iPhone with a USB cable, unlock it and tap **Trust** on the phone.
5. In Sideloadly: drag the `.ipa` onto the window, select your iPhone, enter your separate Apple ID and click **Start**. Enter the verification code if asked.
   - If you get an error that the bundle ID isn't available, open *Advanced options* and enable **Change bundle ID** (use e.g. `com.yourname.velvet`).
6. On the iPhone:
   - enable **Developer Mode**: *Settings → Privacy & Security → Developer Mode* → on, then restart and confirm;
   - trust your certificate: *Settings → General → VPN & Device Management* → your Apple ID → **Trust**.
7. Open **Velvet** and allow **Camera** and **Local Network** access.

To renew after 7 days, repeat step 5 (or enable Sideloadly's automatic refresh).

### Option B — AltStore (refreshes automatically every week)

[AltStore](https://altstore.io/) is an app store for sideloaded apps. A companion program, **AltServer**, runs on your computer and re-signs your apps over Wi-Fi in the background, so the 7-day limit takes care of itself as long as the PC is on and on the same Wi-Fi from time to time.

> Use **AltStore Classic** (the one installed with AltServer). *AltStore PAL* (EU, Japan, Brazil) only installs notarized apps, so it can't install this `.ipa`.

Limits of a free Apple ID: at most **3 sideloaded apps** on the device (AltStore itself uses one) and **10 App IDs per week** (Velvet needs one).

<details open>
<summary><b>Step 1 — Install AltServer on your Windows PC</b> (one time)</summary>

1. Install **iTunes** and **iCloud** downloaded **directly from Apple** — *not* the Microsoft Store versions (AltServer needs their device drivers and Apple ID libraries):
   - iTunes (64-bit): <https://www.apple.com/itunes/download/win64>
   - iCloud: <https://updates.cdn-apple.com/2020/windows/001-39935-20200911-1A70AA56-F448-11EA-8CC0-99D41950005E/iCloudSetup.exe>
     (Apple's last standalone installer, as recommended by the [official AltStore guide](https://faq.altstore.io/altstore-classic/how-to-install-altstore-windows))

   If you already have the Microsoft Store versions, uninstall them first (or see AltStore's [troubleshooting guide](https://faq.altstore.io/altstore-classic/troubleshooting-guide) for a workaround).
2. Download [AltServer for Windows](https://cdn.altstore.io/file/altstore/altinstaller.zip), extract `AltInstaller.zip` and run `Setup.exe`.
3. Start AltServer: type **AltServer** in the Start menu search, choose **Run as administrator**. When Windows Firewall asks, **allow access on private networks**. AltServer runs as an icon in the system tray (click the `^` arrow in the taskbar if you don't see it).

On a Mac, use [AltServer for macOS](https://faq.altstore.io/altstore-classic/how-to-install-altstore-macos) instead (it lives in the menu bar; the rest of this guide is the same).
</details>

<details open>
<summary><b>Step 2 — Install AltStore on your iPhone</b> (one time)</summary>

1. Connect the iPhone to the PC with a USB cable, unlock it and tap **Trust** (enter your passcode).
2. Open **iTunes**, sign in with your Apple ID, click the phone icon, and in *Summary* enable **Sync with this iPhone over Wi-Fi**, then click **Apply**. (This lets AltServer reach the phone over Wi-Fi later.)
3. Click the AltServer tray icon → **Install AltStore** → choose your iPhone.
4. Enter the email and password of your separate Apple ID. They are sent only to Apple, to create the free signing certificate.
5. Wait for the notification *"Installation Succeeded"*. AltStore appears on the iPhone's home screen (restart the iPhone if it doesn't).
6. On the iPhone, trust the certificate: **Settings → General → VPN & Device Management** → under *Developer App* tap your Apple ID → **Trust "…"** → **Trust**.
7. Enable **Developer Mode** (iOS 16+): **Settings → Privacy & Security → Developer Mode** → on → **Restart**. After the restart, unlock the phone and tap **Turn On** when asked.
   (The *Developer Mode* switch only appears after the first sideloaded app has been installed — that's why it comes after step 5.)
</details>

<details open>
<summary><b>Step 3 — Download the Velvet app onto the iPhone</b></summary>

1. On the iPhone, open **Safari** and go to <https://github.com/velutinous/iphone-webcam/releases/latest>.
2. Under *Assets*, tap **`Velvet-<version>-unsigned.ipa`** → **Download**. Safari saves it in the **Files** app → *On My iPhone* (or *iCloud Drive*) → **Downloads**.

   *Alternatively, download it on the PC and copy it to the iPhone through iCloud Drive, or via AirDrop from a Mac.*
</details>

<details open>
<summary><b>Step 4 — Install it with AltStore</b></summary>

1. Make sure **AltServer is running on the PC** and both devices are on the **same Wi-Fi** (or connect the iPhone with the USB cable — that always works).
2. Open **AltStore** on the iPhone. If it asks you to sign in, use the same Apple ID as in step 2 (*Settings* tab → *Sign in with Apple ID*).
3. Go to the **My Apps** tab and tap **+** (top-left).
4. Pick `Velvet-<version>-unsigned.ipa` from **Downloads**.
5. Wait while AltStore signs and installs it (a progress bar is shown; it registers one App ID for the app — you don't need to change the bundle ID). **Velvet** appears on the home screen and in *My Apps* with "Expires in 7 days".
6. Open **Velvet** and tap **Allow** for **Camera** and for **Local Network** — the PC can't find the phone without the Local Network permission. The certificate is the same one you trusted for AltStore, so no extra trust step is needed.
</details>

<details>
<summary><b>Keeping it working (the 7-day limit)</b></summary>

- AltStore **refreshes your apps automatically** in the background when AltServer is running on the PC and the iPhone is on the same Wi-Fi. Keep AltServer running and start it when the PC starts (e.g. put an AltServer shortcut, set to *Run as administrator*, in the Startup folder: press `Win+R`, type `shell:startup`). Keep *Settings → General → Background App Refresh* on for AltStore.
- To refresh manually: open AltStore → **My Apps** → **Refresh All** (with AltServer reachable). Do it any time before the 7 days run out; the counter restarts.
- If the app already expired (it won't open, or iOS says it's *no longer available*): refresh it in AltStore the same way — your settings are kept.
- If **AltStore itself** expired: click the AltServer tray icon → **Install AltStore** again (step 2.3) **without deleting AltStore first**, then tap *Refresh All*.
</details>

<details>
<summary><b>Updating to a new version</b></summary>

Download the new `.ipa` in Safari (step 3), then in AltStore → **My Apps** → **+** pick the new file. It replaces the old version and keeps its settings.
</details>

<details>
<summary><b>AltStore troubleshooting</b></summary>

| Problem | Fix |
|---------|-----|
| *"Could not find AltServer"* | AltServer must be running and on the same Wi-Fi. Allow AltServer through Windows Firewall (private networks), avoid guest/school/work Wi-Fi (it isolates devices), or simply plug the iPhone into the PC with USB and try again. |
| AltServer can't see the iPhone / sign-in hangs | iTunes and iCloud must be the versions from apple.com (not the Microsoft Store) and running; run AltServer **as administrator**; re-plug the cable and tap *Trust* on the iPhone. |
| *"Maximum number of apps"* / 3-app limit | Only 3 sideloaded apps can be active at a time, including AltStore. In *My Apps*, long-press an app → **Deactivate** to free a slot (its data is backed up; tap **ACTIVATE** later to restore it). |
| *"Maximum number of App IDs"* | A free Apple ID can register 10 App IDs per 7 days. Wait until some expire (*My Apps → View App IDs* shows when). |
| *"Untrusted Developer"* when opening an app | Trust the certificate: *Settings → General → VPN & Device Management*. |
| App opens and closes immediately / *"Developer Mode required"* | Turn on *Settings → Privacy & Security → Developer Mode* and restart. |
| The PC never finds the phone in Velvet | *Settings → Privacy & Security → Local Network* → enable **Velvet**, or use *Connect by IP address* in the desktop app. |

More help: [official AltStore troubleshooting guide](https://faq.altstore.io/altstore-classic/troubleshooting-guide).
</details>

### Option C — build with Xcode on a Mac

1. Clone the repository on the Mac and generate the project with [XcodeGen](https://github.com/yonaskolb/XcodeGen):
   ```sh
   brew install xcodegen
   cd ios && xcodegen
   open Velvet.xcodeproj
   ```
2. Xcode → *Settings → Accounts*: add your Apple ID. In the target's *Signing & Capabilities*, choose your *Personal Team*. If the bundle identifier is reported as unavailable, change it to something unique (e.g. `com.yourname.velvet`).
3. Connect the iPhone, enable **Developer Mode** on it (see above), select it as the run destination and press **Run**.
4. Trust the certificate on the iPhone (see above) and allow Camera and Local Network access.

## Using it

1. Start **Velvet** on the PC and open the app on the iPhone. The PC finds the phone automatically and connects; the preview appears in the desktop app.
   To pick another phone, use the **Device** list in the left panel. If the phone isn't found (some routers block discovery), click **Connect by IP address…** and enter the IP shown in the iPhone app.
2. Mount the iPhone in **landscape** (either direction — the image is kept upright). The app must stay open in the foreground; the screen won't auto-lock.
3. In your video app choose the camera **Velvet**.

The desktop app follows the Windows 11 look (light or dark, matching Windows): the **left panel** holds the device and the effects, the **title bar** shows whether an app is using the camera and the chosen resolution, and the **status panel** on the right (toggle with the panel button in the title bar) shows connection details. The **gear** button opens **Settings**: app theme, *Run at startup*, *Close to tray*, connect by IP, automatic reconnection, resolution, GPU decoding and camera status (Ctrl+1…5 switch between its pages).

Closing the window keeps the camera running in the **system tray**; right-click the tray icon to show or hide the window, switch or disconnect the iPhone, open Settings or quit. Turn off **Close to tray** in Settings if you'd rather have the × button quit the app. The camera switch button on the iPhone toggles front/back camera.

### Resolution

Click the resolution button in the title bar (e.g. **1080p 30FPS**) or use *Settings → Video → Resolution*:

| Format | Wi-Fi bandwidth | Good for |
|--------|-----------------|----------|
| 4K · 30 fps | ~30 Mbit/s | Sharpest picture (OBS, recordings) |
| 4K → 1080p · 30 fps | ~30 Mbit/s | Films in 4K, gives apps 1080p: sharper when zoomed in, for apps that can't use 4K (Discord) |
| 1080p · 60 fps | ~15 Mbit/s | Smooth motion |
| **1080p · 30 fps** (default) | ~7.5 Mbit/s | Works with every video app |
| 720p · 60 fps | ~6.6 Mbit/s | Smooth motion on slower Wi-Fi |
| 720p · 30 fps | ~3.3 Mbit/s | Lowest bandwidth |

The iPhone switches its camera to that format and the virtual camera offers exactly that size and frame rate to apps. An app that is already using the camera keeps its current format (scaled) until it turns its camera off and on.

### Use a USB cable

A cable is steadier than Wi-Fi, especially at 4K with *High* or *Maximum* quality. It needs iTunes on the PC, because the connection goes through Apple's USB service.

1. Plug in the iPhone, unlock it, tap **Trust** if asked, and open Velvet on it.
2. In the desktop app, pick **iPhone on the cable** from the device list. Velvet opens iTunes if it isn't running; leave it open.

### Looks

Set up the picture the way you like it, click the save button under **Looks** and give it a name, e.g. *Evening*. Picking a look later switches quality, lens, brightness, colour, background, light, framing and retouch in one go. Saving under the same name replaces the look.

### Backgrounds and studio light

Under **Background**, blur the room behind you, or pick a scene or your own picture instead (click **+**, or drop a picture on the left panel). The iPhone, or your PC if you use a webcam, finds the people in the picture, so it works in every video app and nothing goes online. If Velvet can't tell for a moment where you are, it hides more rather than showing your room.

**Studio light** brightens you from the side you choose, with a strength and warmth to taste, and leaves the room as it is.

Both are hard work at 4K and 60 fps; if the frame rate drops, choose a smaller format. With an iPhone, they need the same version of Velvet on the iPhone.

### Overlays

Click **Add** under **Overlays** and pick a picture, text, a name tag, a clock, a countdown, a frame or an animated frame. Drag it on the preview to move it, pull a corner to resize it. You can also drop pictures and GIFs onto the preview. Everyone you call sees them, in every app, and they're never mirrored or zoomed with the camera.

**Be right back** covers your whole picture with one click until you click **I'm back**. If you restart Velvet meanwhile, the cover stays on. It doesn't mute your microphone.

### Microphone

Velvet can also use your iPhone's microphone. Windows needs the free program [VB-CABLE](https://vb-audio.com/Cable/) for this, which is made by VB-Audio and installed separately. Then turn on **Settings → Microphone → Use iPhone microphone**, allow the microphone on your iPhone, and pick **CABLE Output** as the microphone in your video app. It's off by default, and the iPhone only records while it's on.

### Colour filters and grading files

Pick a **Filter** and set its strength, or adjust contrast, saturation and vignette yourself. To use a colour grading file, click **+** or drop a `.cube` file on the window. Use files made for normal (Rec.709) video. The [guide](docs/GUIDE.md#colour-grading-files-luts) explains where to find them.

The colours are changed on the PC's graphics card, after framing and retouch. On a Snapdragon X Elite this adds about 0.2 ms to a 4K frame.

### Framing and retouch

The iPhone app detects faces (Apple's Vision framework, a few times per second) and sends their positions to the PC; for a webcam, Windows' own face detector does it. On the PC the effects are applied on the GPU to the final picture — so they work in every video app.

- **Follow my face** (auto-framing): the picture zooms in and smoothly pans to keep your face (or all faces) well framed, and zooms back out a couple of seconds after nobody is visible.
- **Frame me**: zooms in on your face once and keeps that framing — it doesn't follow you, which is calmer if you move around a bit. Click it again to re-frame, or **Reset** to zoom back out.
- The slider goes from *Wide* (head and shoulders) to *Tight* (head fills the picture) for both; zoom is limited to 3×.
- **Retouch**: **Reduce redness** evens out a red complexion; **Smooth skin** softens skin texture while keeping eyes, hair and edges sharp. Both only touch skin-coloured pixels inside the detected face area, so red clothes or objects stay as they are. (With an older iPhone app version that doesn't send face positions, retouching applies to all skin-coloured pixels.)

Effects need a DirectX 11 graphics card (any PC that runs Windows 11 has one); the line under the framing slider shows whether a face is detected.

## Troubleshooting

| Symptom | Fix |
|---------|-----|
| The setup says this PC isn't supported | You downloaded the wrong architecture (x64 vs arm64), or the PC runs Windows 10. |
| Red banner "The virtual camera isn't available" | Reinstall with the setup program (it registers the camera). Windows 11 is required. |
| The phone doesn't appear in the list | Same network? App open on the iPhone? *Settings → Privacy & Security → Local Network → Velvet* enabled? Guest/public Wi-Fi often isolates devices. Use *Connect by IP address*. |
| My webcam doesn't start | Close other apps that use it, and pick **Velvet** in them instead. Allow desktop apps to use the camera in *Settings → Privacy & security → Camera*. Then unplug it and plug it back in. |
| "This PC is too slow for this effect" | Choose 720p, or turn the background or blur off. |
| Video apps show a gray picture | The desktop app isn't receiving video — check its status panel. |
| Choppy video / freezes | Choose a lower resolution (title bar button), move closer to the router, use 5/6 GHz Wi-Fi, connect the PC by Ethernet. |
| Decoder shows `CPU (software)` and < 30 fps | GPU decoding isn't available: update the graphics driver. |
| A video app still uses the old resolution | Apps keep the format they opened the camera with: turn the camera off and on in the app. |
| The status shows a lower resolution or frame rate than chosen | That iPhone camera doesn't support the chosen format (e.g. 60 fps on an older front camera) and sends the closest one; the PC scales it. Or the iPhone app is older than 1.3 — update it. |
| "Face detection needs the latest iPhone app" | Install the current `.ipa` on the iPhone. |
| Framing doesn't zoom | Make sure the face is detected (line under the framing slider); a face that already fills much of the picture needs little or no zoom — try *Tight*. |
| The iPhone app stopped opening | The 7-day free signing expired — sideload it again. |

## Build from source

<details>
<summary>Windows (x64 / ARM64)</summary>

Prerequisites: Visual Studio 2022 or Build Tools with the *Desktop development with C++* workload (plus *MSVC ARM64 build tools* for ARM64), CMake, a Windows 11 SDK, the .NET 10 SDK and, for the installer, [Inno Setup 6](https://jrsoftware.org/isinfo.php).

```powershell
cd windows
.\build.cmd x64 1.0.0                              # or: .\build.cmd arm64 1.0.0  →  build\<arch>\app
.\installer\package.ps1 -Arch x64 -Version 1.0.0   # →  build\dist\Velvet-Setup-1.0.0-x64.exe and .zip
```

The build downloads [ONNX Runtime](https://github.com/microsoft/onnxruntime) once, with a fixed version and checksum ([get-onnxruntime.ps1](windows/scripts/get-onnxruntime.ps1)).

To install a local build directly: `powershell -ExecutionPolicy Bypass -File .\scripts\install.ps1` (elevated).

Testing without an iPhone:

```powershell
.\build\x64\native\FakePhone.exe --width 3840 --height 2160   # moving 4K test pattern with a synthetic face on 127.0.0.1:5005
                                                              # follows format requests like the iPhone (--fixed-format: ignore them);
                                                              # --face-size 0.15, --still-face, --no-faces: no face data, --no-face: plain pattern
# Run the desktop app next to an installed copy, without touching the real virtual camera:
.\build\x64\app\Velvet.exe --dev                        # then connect to 127.0.0.1
# or headless, saving the processed picture:
.\build\x64\app\VelvetCli.exe --ip 127.0.0.1 --no-camera --format 1080p60 --frame-once --redness 80 --smooth 60 --snapshot out.bmp
.\build\x64\native\CaptureTest.exe capture.png 90             # opens the virtual camera, prints the offered format and fps, saves a frame
.\build\x64\native\CaptureTest.exe capture.png 90 0 .\build\x64\native\VelvetSource.dll   # same, loading the camera source in-process
```
</details>

<details>
<summary>iPhone app</summary>

On a Mac with Xcode: `ios/build-ipa.sh <version> <build>` produces an unsigned `ios/build/Velvet-<version>-unsigned.ipa`, or open the XcodeGen project as described in *Option C*.
</details>

<details>
<summary>Releases (CI)</summary>

[GitHub Actions](.github/workflows/build.yml) builds the Windows x64 and ARM64 installers/zips and the unsigned iOS `.ipa` for every push and pull request (downloadable as workflow artifacts). Pushing a tag like `v1.2.3` publishes them as a GitHub Release:

```sh
git tag v1.2.3 && git push origin v1.2.3
```
</details>

## How it works

```
 iPhone app (Swift)                         Windows PC
┌──────────────────────┐ Wi-Fi or USB  ┌───────────────────────────────┐  shared   ┌────────────────────────────┐
│ AVCapture 4K30       │──────────────▶│ Velvet.exe (WPF desktop)      │  memory   │ VelvetSource.dll           │
│ VideoToolbox H.264   │  H.264 Annex B │  └ VelvetEngine.dll           │─────────▶│ Media Foundation virtual   │──▶ Zoom, Teams,
│ Bonjour + TCP :5005  │◀── 'K' (IDR) ──│    mDNS, GPU decode, vcam reg. │   NV12    │ camera (in Frame Server)   │    OBS, Camera…
└──────────────────────┘               └───────────────────────────────┘           └────────────────────────────┘
```

| Path | What |
|------|------|
| [ios/](ios/) | iPhone app (SwiftUI, AVFoundation, VideoToolbox, Network.framework) |
| [windows/desktop/](windows/desktop/) | Desktop app (C# WPF, .NET 10, Fluent design with [WPF UI](https://github.com/lepoco/wpfui)): preview, device and effect controls, status, Settings window, tray |
| [windows/engine/](windows/engine/) | `VelvetEngine.dll` (C++): discovery, connection, GPU H.264 decoding, webcams (Media Foundation), finding people and faces for them, GPU effects (auto-framing, retouch, backgrounds, light, overlays), virtual camera registration, preview — C API in [VelvetEngine.h](windows/engine/VelvetEngine.h) |
| [windows/source/](windows/source/) | Virtual camera media source DLL, loaded by the Windows Camera Frame Server |
| [windows/common/SharedFrame.h](windows/common/SharedFrame.h) | Shared-memory contract between the engine and the source DLL |
| [windows/cli/](windows/cli/) | `VelvetCli.exe`, a console front end for the engine |
| [windows/installer/](windows/installer/) | Inno Setup script and packaging script |
| [windows/tools/](windows/tools/) | `FakePhone` (test stream server), `CaptureTest` (reads from the virtual camera), `PictureTest` (checks the commands sent to the iPhone), `ColorTest` (checks filters and `.cube` files), `BackgroundTest` (checks backgrounds and studio light), `OverlayTest` (checks overlays), `FrameTest` (checks animated frames), `AudioBufferTest` (checks the microphone's sound buffer), `WebcamTest` (checks webcams, with a pretend one), `PersonTest` and `BlurTest` (check finding people and the blur for webcams) and `UsbTest` (checks the cable connection) |

**Protocol.** The iPhone listens on TCP port 5005 and advertises `_velvetcam._tcp` via Bonjour. Each message is `uint32 big-endian length | uint8 type | payload`:
type `1` = H.264 access unit (Annex B; keyframes carry SPS/PPS), type `2` = face detections (`uint8 count`, then `count × (x, y, w, h)` as little-endian float32, normalized to the video frame, origin top-left; sent ~6×/s), type `3` = outline of the people in the next type `1` message (`uint8 flags`, 1 = this frame's background is blurred; `uint16 BE width`, `uint16 BE height`, then runs of `uint8 length - 1`, `uint8 value`; 0×0 = not available), type `4` = sound of the microphone (48 kHz mono, signed 16-bit little-endian; empty = not allowed on the iPhone), sent only while asked for. Receivers ignore unknown types. The PC sends `K` to request a keyframe and `F` + `uint16 BE width` + `uint16 BE height` + `uint8 fps` to select the capture format, and `Q` + 6 bytes (each `0x80 + value`: quality, brightness, lock brightness, warmth, lock focus, lens) for the picture settings, and `B` + `0x80 + strength` (0-100, 0 = off) for the background blur, `M` + `0x80 + 0/1` to switch the outlines (type `3`) off or on, `D` + `0x80 + focus` (0 = automatic, 1-101 = near to far) for the focus, and `T` + `0x80 + x` + `0x80 + y` (0-100 %) to focus once on a point, and `A` + `0x80 + 0/1` to switch the microphone (type `4`) off or on. Over a cable the same connection goes through the usbmux service of iTunes on `127.0.0.1:27015` ([UsbMux.cpp](windows/engine/UsbMux.cpp)). When the network can't keep up, the phone drops frames until the next keyframe.

**Virtual camera format.** The app that registered the camera writes the chosen format to `%ProgramData%\Velvet\camera-format.txt`; the camera source (running in the Windows Camera Frame Server as LOCAL SERVICE) offers exactly that format. Because the Frame Server keeps a camera source alive while the camera is registered, the engine re-registers the camera after a format change as soon as no app is using it. Installers stop the Frame Server service so an updated camera DLL is loaded (Windows restarts it on demand).

**Effects pipeline.** Decoded frames stay on the GPU: two pixel-shader passes produce the final NV12 picture at the chosen output size — crop/zoom from the face tracker (follow or on-demand hold), letterboxing, mirror/rotate, bilateral skin smoothing on luma and redness reduction on chroma, masked by a YCbCr skin-tone classifier and the (motion-extrapolated) face ellipses ([VideoEffects.cpp](windows/engine/VideoEffects.cpp), [FaceTracker.cpp](windows/engine/FaceTracker.cpp)).

**Webcams.** A Media Foundation source reader delivers the picture as NV12 ([WebcamReader.cpp](windows/engine/WebcamReader.cpp)); webcams are listed without opening them ([WebcamList.cpp](windows/engine/WebcamList.cpp)). People are found by MediaPipe's selfie segmentation model in ONNX Runtime on the processor ([PersonFinder.cpp](windows/engine/PersonFinder.cpp)), faces by Windows' FaceDetector ([FaceFinder.cpp](windows/engine/FaceFinder.cpp)). An outline is only ever used with the picture it was made from; without one, the whole picture is hidden or blurred.

**Microphone.** Windows has no supported way for an ordinary app to create a microphone, so the engine plays the sound into VB-CABLE, and never into any other output ([MicOutput.cpp](windows/engine/MicOutput.cpp)). When more than 150 ms piles up it skips ahead ([AudioBuffer.h](windows/engine/AudioBuffer.h)).

**Limitations / ideas.** HEVC would halve bandwidth but Windows needs the paid HEVC extension to decode it.

## License

[Apache License 2.0](LICENSE). Based on [liamniou/iphone-webcam](https://github.com/liamniou/iphone-webcam) 1.3.0; the git history shows what was changed since.

The desktop app uses [WPF UI](https://github.com/lepoco/wpfui) (MIT License) for its Windows 11 (Fluent) controls, Mica backdrop and theming. For webcams it includes [ONNX Runtime](https://github.com/microsoft/onnxruntime) (MIT License, by Microsoft) and the [MediaPipe](https://github.com/google-ai-edge/mediapipe) selfie segmentation model (Apache License 2.0, by Google; [where it comes from](windows/models/SOURCE.md)). Their licences are in the `licences` folder of the installed app.
