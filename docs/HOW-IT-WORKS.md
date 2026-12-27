# Velvet: what it is and how it works

A complete explanation of the project, for anyone who wants to understand it, improve it or suggest ideas.

## In short

Velvet turns an iPhone into a webcam for Windows 11. An iPhone has a far better camera than almost any laptop or webcam, and most people already own one. Several apps do this but charge a subscription for the good parts, such as higher resolution, filters or removing a watermark. Velvet gives you all of it for free, as open source, with no account, ads or servers. A small Velvet badge on the picture helps it spread; anyone can turn it off for free.

It has two parts:

- an **iPhone app** that films and sends the picture
- a **Windows app** that receives it, improves it and offers it to every other app as a camera called *Velvet*

## What it can do

| Feature | Detail |
|---|---|
| Sizes | 4K at 30 fps, 1080p and 720p at 30 or 60 fps, and *4K → 1080p*, which films in 4K for apps that only accept 1080p |
| Connection | Wi-Fi, or a USB cable |
| Camera | Main, ultra-wide or telephoto lens, front camera, brightness, colour warmth, locks for brightness and focus |
| Quality | Standard, High or Maximum data rate |
| Background blur | Done on the iPhone, so it works in every app |
| Colour | 10 built-in filters, your own `.cube` colour grading files (LUTs), strength, contrast, saturation, vignette |
| Framing | Follows your face, or zooms in on it once |
| Retouch | Less redness, smoother skin, only on the face |
| Badge | A small "Velvet" badge in the corner, on at first, with a free off switch and an explanation in the app |
| Looks | Saves the settings above under a name, to switch in one click |

## The path of one picture

1. **The iPhone films a frame** (AVFoundation) at the size the PC asked for.
2. **Blur, if it's on.** Apple's Vision framework finds the people in the frame. Everything else is replaced by a blurred copy (Core Image, on the graphics chip). If that fails for a frame, the frame is dropped, so a sharp background is never sent by accident.
3. **Faces are located** a few times per second, and their positions are sent along.
4. **The frame is compressed** to H.264 by the iPhone's video chip (VideoToolbox).
5. **It travels to the PC** over one TCP connection. Over Wi-Fi the PC finds the phone by itself (Bonjour). Over the cable it goes through *usbmux*, the service iTunes installs to talk to iPhones.
6. **The PC decompresses it** on the graphics card (Media Foundation, Direct3D 11).
7. **Effects are applied** on the graphics card in one pass: crop for framing, retouch, then colour, then the badge. The frame stays on the graphics card until the end, which keeps it fast.
8. **It's handed to a virtual camera** through shared memory. Windows 11 loads that camera into its own camera service, so Discord, Zoom, Teams, OBS and browsers see it like any webcam.

On a Snapdragon X Elite laptop, step 7 takes about 4 ms for a 4K frame. A colour filter is about 0.2 ms of that. At 30 fps there are 33 ms available.

## How colour grading works

A LUT is a table that says "this colour becomes that colour". Built-in filters and `.cube` files both become such a table with, for example, 33 × 33 × 33 entries, stored as a 3D texture. The graphics card looks up every pixel and blends between neighbouring entries. The cost is the same for a simple filter and a complicated film look.

## The connection

The iPhone listens on TCP port 5005.

- **iPhone to PC:** 4-byte length, 1-byte type, then the content. Type 1 is video (H.264), type 2 is face positions.
- **PC to iPhone:** short commands. `K` asks for a fresh full frame, `F` sets size and frame rate, `Q` sets the picture settings, `B` sets the blur.

The connection isn't encrypted or password-protected. Anyone on the same network who knows how could watch the stream while the app is open. That's acceptable at home; on public Wi-Fi, use the cable.

## The code

| Folder | Language | Contents |
|---|---|---|
| `ios/` | Swift, SwiftUI | The iPhone app |
| `windows/engine/` | C++20 | Connection, decoding, effects, colour, virtual camera control |
| `windows/source/` | C++ | The virtual camera that Windows loads |
| `windows/desktop/` | C#, WPF | The Windows app people see |
| `windows/tools/` | C++ | Test programs: a pretend phone, and checks for the commands, the cable and the colours |

GitHub builds everything automatically for normal (x64) and Snapdragon (ARM64) PCs, plus the iPhone app. No Mac is needed to work on it.

Velvet is based on [iphone-webcam by liamniou](https://github.com/liamniou/iphone-webcam), under the Apache 2.0 licence. The original provided the streaming, decoding, virtual camera, framing and retouch. Velvet added the picture quality controls, 4K → 1080p, the cable, blur, looks, filters and LUTs, the help and the new design.

## Current limits

- **Installing on the iPhone is the hard part.** Velvet isn't in the App Store. People install it with a tool such as iloader and their own Apple ID, and with a free Apple ID it stops after 7 days and has to be installed again. The App Store or TestFlight would solve this but needs Apple's developer programme, which costs 99 US dollars a year.
- **The Windows installer isn't signed**, so Windows shows a warning. A certificate costs money.
- **Windows 11 only.** Windows 10 has no virtual camera feature like this.
- **The cable needs iTunes** running on the PC.
- **No sound.** Velvet only sends the picture.
- **8-bit colour**, so no HDR or Log video. LUTs made for Log footage look too strong.
- **The iPhone must stay open** on Velvet, and gets warm in long 4K sessions.
- **One phone at a time.**
- **Not every app can use a 4K camera.** Discord is one; it needs 1080p or 4K → 1080p.

## Ideas being considered

- Make the iPhone install and the weekly renewal much easier
- Use the iPhone's microphone
- Replace the background with a picture, not just blur it
- 10-bit colour and HEVC for better quality at the same data rate
- Several iPhones as several cameras
- Control from a Stream Deck or keyboard shortcuts
- An Android app and a Mac version

Have a better idea? Open an issue, or email dev@noface.cc.
