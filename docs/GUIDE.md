# Velvet: the full guide

Velvet turns your iPhone into a webcam for Windows. It's free and open source. This guide takes you from nothing to a good-looking picture in Discord, Zoom or any other app.

**On this page**

1. [What you need](#what-you-need)
2. [Install Velvet on your PC](#1-install-velvet-on-your-pc)
3. [Install Velvet on your iPhone](#2-install-velvet-on-your-iphone)
4. [Connect them](#3-connect-them)
5. [Use it in your apps](#4-use-it-in-your-apps)
6. [Make it look good](#make-it-look-good)
7. [Colour grading files (LUTs)](#colour-grading-files-luts)
8. [When something goes wrong](#when-something-goes-wrong)

![Velvet on a PC, with a test picture](images/velvet-main.png)

## What you need

- A PC with **Windows 11**. Windows 10 doesn't have the camera feature Velvet uses.
- An **iPhone** with iOS 16 or later.
- A free **Apple ID**, to put the app on your iPhone.
- The **USB cable** that fits your iPhone. You need it once for installing; after that Wi-Fi works too.
- **iTunes** for Windows, from the [Microsoft Store](https://apps.microsoft.com/detail/9pb2mz1zmb1s) or Apple. It lets the PC talk to the iPhone over the cable.

Setting up takes most people 15 to 20 minutes, almost all of it for the iPhone part.

## 1. Install Velvet on your PC

1. Open the [latest release](https://github.com/velutinous/iphone-webcam/releases/latest).
2. Download the setup file for your PC:
   - most PCs: the one ending in **x64.exe**
   - PCs with a Snapdragon processor: the one ending in **arm64.exe**

   Not sure? Open *Settings → System → About* and look at *System type*.
3. Run it. If Windows says it protected your PC, that's because the installer isn't signed with a paid certificate. Click **More info**, then **Run anyway**.
4. Say yes to the administrator question. Velvet needs it to add the camera to Windows.

## 2. Install Velvet on your iPhone

Velvet isn't in the App Store, so you install it yourself with your own Apple ID. The easiest tool for that is [iloader](https://iloader.app), which is free and open source.

1. On your PC, open the [latest release](https://github.com/velutinous/iphone-webcam/releases/latest) and download the file ending in **unsigned.ipa**.
2. Install **iTunes** and open it once.
3. Install **iloader** from [iloader.app](https://iloader.app) and open it.
4. Plug in your iPhone, unlock it and tap **Trust**.
5. In iloader, sign in with your Apple ID and type the code Apple sends you. If you'd rather not use your main account, make a second free Apple ID just for this.
6. Choose your iPhone, click **Import IPA** and pick the file from step 1.
7. On the iPhone, allow the app to run:
   - *Settings → General → VPN & Device Management* → your Apple ID → **Trust**
   - *Settings → Privacy & Security → Developer Mode* → turn it on and restart
8. Open **Velvet** on the iPhone. Allow **Camera** and **Local Network**.

> **It stops after 7 days.** Apple lets free accounts run their own apps for a week at a time. When Velvet won't open any more, plug in the iPhone and repeat steps 4 to 6. Your settings are kept. The [README](../README.md#install-on-iphone) describes AltStore, which can renew it for you.

## 3. Connect them

Keep Velvet **open on the iPhone**, with the phone sideways. The screen has to stay on, but you can tap the **moon** to make it dark; the phone then stays cooler.

**With a cable (steadiest, best for 4K)**

1. Plug in the iPhone and unlock it.
2. In Velvet on the PC, open the **Device** list and pick **iPhone on the cable**.
3. Leave iTunes open. Velvet starts it for you if it's closed.

**Over Wi-Fi**

1. Put both devices on the same Wi-Fi.
2. Your iPhone appears in the **Device** list by itself. Pick it.

You should now see yourself in Velvet.

## 4. Use it in your apps

Leave Velvet running and pick the camera called **Velvet**:

| App | Where |
|---|---|
| Discord | User Settings → Voice & Video → Camera |
| Zoom | Settings → Video & effects → Camera |
| Teams | Settings → Devices → Camera |
| OBS | Sources → + → Video Capture Device |
| Browser | Click the camera icon in the address bar |

You can close Velvet's window. It keeps running next to the clock.

**Which size should I pick?** Click the size at the top of Velvet.

| Choose | When |
|---|---|
| **1080p · 60 fps** | Calls and streaming; the smoothest |
| **4K → 1080p** | Discord and other apps that can't use 4K; the sharpest 1080p |
| **4K · 30 fps** | Recording, or OBS |
| **720p** | Weak Wi-Fi |

After changing the size, switch the camera off and on in your app.

## Make it look good

The best thing you can do is free: put a lamp or window **in front of you**, not behind you. Then, in the left panel:

- **Picture quality.** With a cable, choose *High* or *Maximum*. Try the lenses, and lock the brightness if the picture keeps changing when you move.
- **Blur background** hides the room behind you.
- **Colour.** Pick a filter and lower its strength until it looks natural. 50 to 70 % is often enough. *Contrast*, *Saturation* and *Vignette* work with or without a filter.
- **Framing.** *Follow my face* keeps you in the middle; *Frame me* zooms in once.
- **Retouch** evens out red skin and softens it. A little goes a long way.
- **Looks.** Happy with it? Click the save button under **Looks** and name it, for example *Evening*. One click brings it all back.

## Colour grading files (LUTs)

A LUT is a small file that changes colours in a precise way. Film makers use them to give a video its look, and Velvet can use them on your webcam, at every size up to 4K. The files end in **.cube**.

**Add one**

1. Under **Colour**, click **+** and choose your `.cube` file, or drop it anywhere on the window.
2. It's now in the **Filter** list with the built-in ones. Velvet keeps its own copy, so you can move or delete the original.
3. Set **Filter strength** to taste.

**Where to get them**

- Search for "free Rec.709 LUT .cube".
- Make your own: in DaVinci Resolve (free), grade a picture, right-click it in the Color page, then choose *Generate LUT → 33 Point Cube*. Photoshop can export one with *File → Export → Color Lookup Tables*.

**Pick the right kind.** Choose LUTs made for normal video, usually called *Rec.709*, *creative* or *look* LUTs. LUTs called *Log to Rec.709* or named after a camera's log mode (S-Log, V-Log, Apple Log) are made for flat grey footage. On a webcam picture they look much too strong.

**What works:** `.cube` files with a 3D table of up to 129 points, or a 1D table. If Velvet can't use a file, it says why. Other types, such as `.3dl` or `.look`, need converting to `.cube` first.

## When something goes wrong

| Problem | Try this |
|---|---|
| The iPhone isn't in the list | Same Wi-Fi? Velvet open on the iPhone? On the iPhone: *Settings → Privacy & Security → Local Network → Velvet* on. Turn off VPNs. Otherwise use the cable, or **Connect by IP address** with the address shown on the iPhone. |
| The cable doesn't connect | Read the message in Velvet on the PC; it says what's missing: iTunes, the iPhone, or the app on the iPhone. Then unplug the cable and plug it back in. |
| Discord keeps loading or stays black | Choose **4K → 1080p** or **1080p**, then switch the camera off and on in Discord. |
| My app doesn't list Velvet | Start Velvet first, then restart the app. |
| The picture stutters | Use the cable. On Wi-Fi, choose *Standard* quality and 1080p. |
| The iPhone gets hot | Tap the moon, take off the case, use 30 fps, and turn off blur. |
| Colours look wrong | Click **Reset** under **Colour**, and turn **Automatic colour** on. |
| Velvet won't open on the iPhone | The 7 days are over. [Install it again](#2-install-velvet-on-your-iphone). |

**Still stuck?** Email **[dev@noface.cc](mailto:dev@noface.cc?subject=Velvet)**. Say what you did, what happened, and which Windows and iPhone you have. In Velvet, *Help → Email support* fills in the technical details for you.

## Privacy

The picture goes straight from your iPhone to your PC, over your own Wi-Fi or cable. Velvet has no account, no ads and no servers.
