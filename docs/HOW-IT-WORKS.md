# Velvet: what it is and how it works

A complete explanation of the project, for anyone who wants to understand it, improve it or suggest ideas.

## In short

Velvet turns an iPhone into a webcam for Windows 11, and works with a normal webcam too. An iPhone has a far better camera than almost any laptop or webcam, and most people already own one. Several apps do this but charge a subscription for the good parts, such as higher resolution, filters or removing a watermark. Velvet gives you all of it for free, as open source, with no account, ads or servers. A small Velvet badge on the picture helps it spread; anyone can turn it off for free.

It has two parts:

- an **iPhone app** that films and sends the picture (not needed for a webcam)
- a **Windows app** that receives it, improves it and offers it to every other app as a camera called *Velvet*

## What it can do

| Feature | Detail |
|---|---|
| Sizes | 4K at 30 fps, 1080p and 720p at 30 or 60 fps, and *4K → 1080p*, which films in 4K for apps that only accept 1080p |
| Connection | Wi-Fi or a USB cable for an iPhone, or any webcam Windows knows |
| iPhone camera | Main, ultra-wide or telephoto lens, front camera, brightness, colour warmth, locks for brightness and focus |
| iPhone quality | Standard, High or Maximum data rate |
| Background | Blurred, or replaced by a built-in scene or your own picture, in every app |
| Studio light | Brightens the people from the side you choose, not the room |
| Overlays | Pictures, GIFs, text, name tag, clock, countdown, frame, animated frame, and a "Be right back" cover |
| Colour | 10 built-in filters, your own `.cube` colour grading files (LUTs), strength, contrast, saturation, vignette |
| Framing | Follows your face, or zooms in on it once |
| Retouch | Less redness, smoother skin, only on the face |
| Badge | A small "Velvet" badge in the corner, on at first, with a free off switch and an explanation in the app |
| Looks | Saves the settings above under a name, to switch in one click |

## The path of one picture

1. **The iPhone films a frame** (AVFoundation) at the size the PC asked for.
2. **People are found, if a background or the studio light is on.** Apple's Vision framework does this on the iPhone. For blur, everything else is replaced by a blurred copy (Core Image, on the graphics chip); if that fails for a frame, the frame is dropped, so a sharp background is never sent by accident. For a new background or the light, the outline of the people is sent along with the frame.
3. **Faces are located** a few times per second, and their positions are sent along.
4. **The frame is compressed** to H.264 by the iPhone's video chip (VideoToolbox).
5. **It travels to the PC** over one TCP connection. Over Wi-Fi the PC finds the phone by itself (Bonjour). Over the cable it goes through *usbmux*, the service iTunes installs to talk to iPhones.
6. **The PC decompresses it** on the graphics card (Media Foundation, Direct3D 11).
7. **Effects are applied** on the graphics card in one pass: crop for framing, retouch, the new background and the light, then colour, then the animated frame, then the other overlays, then the badge. An animated frame is drawn just before that, in a small pass of its own, at 1080p at most. If the outline of the people is missing, a new background covers the whole picture. If the graphics card fails, overlays are drawn without it, so "Be right back" keeps hiding you. The frame stays on the graphics card until the end, which keeps it fast.
8. **It's handed to a virtual camera** through shared memory. Windows 11 loads that camera into its own camera service, so Discord, Zoom, Teams, OBS and browsers see it like any webcam.

On a Snapdragon X Elite laptop, step 7 takes about 4 ms for a simple 4K frame, of which a colour filter is about 0.2 ms. With background, light, retouch, colour and an overlay all on, it's about 16 ms, and more while other programs use the graphics card. An animated frame adds about 1 to 5 ms, depending on the style. At 30 fps there are 33 ms available.

## With a normal webcam

The PC takes over what the iPhone does, and the rest of the path stays the same.

1. **Windows delivers the picture** (Media Foundation), in the webcam's format that fits the chosen size best. Velvet lists webcams without opening them, and opens one only when you pick it, or at start if it was the last one you used.
2. **People are found on the processor**, if a background, blur or the studio light is on. A small copy of the picture goes through MediaPipe's selfie segmentation model, run by ONNX Runtime. On a Snapdragon X Elite that takes about 9 ms.
3. **Faces are located** several times per second by the detector that comes with Windows.
4. **The blur is made on the graphics card.** People are left out of the blurred copy, so their colours don't glow into the room.

An outline is only used with the very picture it was made from. Without one, the new background covers everything or all of it is blurred, and if the graphics card can't do the effects, the picture is black. The room is never shown sharp by accident.

## How colour grading works

A LUT is a table that says "this colour becomes that colour". Built-in filters and `.cube` files both become such a table with, for example, 33 × 33 × 33 entries, stored as a 3D texture. The graphics card looks up every pixel and blends between neighbouring entries. The cost is the same for a simple filter and a complicated film look.

## The connection

The iPhone listens on TCP port 5005.

- **iPhone to PC:** 4-byte length, 1-byte type, then the content. Type 1 is video (H.264), type 2 is face positions, type 3 is the outline of the people.
- **PC to iPhone:** short commands. `K` asks for a fresh full frame, `F` sets size and frame rate, `Q` sets the picture settings, `B` sets the blur, `M` asks for outlines, `D` and `T` set the focus.

The connection isn't encrypted or password-protected. Anyone on the same network who knows how could watch the stream while the app is open. That's acceptable at home; on public Wi-Fi, use the cable.

## The code

| Folder | Language | Contents |
|---|---|---|
| `ios/` | Swift, SwiftUI | The iPhone app |
| `windows/engine/` | C++20 | Connection, decoding, effects, colour, virtual camera control |
| `windows/source/` | C++ | The virtual camera that Windows loads |
| `windows/desktop/` | C#, WPF | The Windows app people see |
| `windows/tools/` | C++ | Test programs: a pretend phone, and checks for the commands, the cable, the colours, backgrounds, light and overlays |

GitHub builds everything automatically for normal (x64) and Snapdragon (ARM64) PCs, plus the iPhone app. No Mac is needed to work on it.

For webcams, Velvet includes ONNX Runtime (MIT licence, by Microsoft) and the MediaPipe selfie segmentation model (Apache 2.0, by Google). Their licences are in the `licences` folder of the installed app.

Velvet is based on [iphone-webcam by liamniou](https://github.com/liamniou/iphone-webcam), under the Apache 2.0 licence. The original provided the streaming, decoding, virtual camera, framing and retouch. Velvet added the picture quality controls, 4K → 1080p, the cable, backgrounds, studio light, overlays, looks, filters and LUTs, the help and the new design.

## Current limits

- **Installing on the iPhone is the hard part.** Velvet isn't in the App Store. People install it with a tool such as iloader and their own Apple ID, and with a free Apple ID it stops after 7 days and has to be installed again. The App Store or TestFlight would solve this but needs Apple's developer programme, which costs 99 US dollars a year.
- **The Windows installer isn't signed**, so Windows shows a warning. A certificate costs money.
- **Windows 11 only.** Windows 10 has no virtual camera feature like this.
- **The cable needs iTunes** running on the PC.
- **The microphone needs VB-CABLE.** Windows doesn't let an ordinary app add a microphone, so Velvet plays the sound into that separate program.
- **8-bit colour**, so no HDR or Log video. LUTs made for Log footage look too strong.
- **The iPhone must stay open** on Velvet, and gets warm in long 4K sessions.
- **One camera at a time.**
- **Webcams:** very distant people and extreme close-ups aren't always found. Background effects are hard work for an older PC; Velvet says so if the picture gets jerky.
- **Not every app can use a 4K camera.** Discord is one; it needs 1080p or 4K → 1080p.

## Ideas being considered

- Make the iPhone install and the weekly renewal much easier
- Eye contact correction
- 10-bit colour and HEVC for better quality at the same data rate
- Several iPhones as several cameras
- Control from a Stream Deck or keyboard shortcuts
- An Android app and a Mac version

Have a better idea? Open an issue, or email dev@noface.cc.
