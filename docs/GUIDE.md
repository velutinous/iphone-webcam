# Velvet: the full guide

Velvet turns your iPhone into a webcam for Windows, or makes the webcam you have look better. It's free and open source. This guide takes you from nothing to a good-looking picture in Discord, Zoom or any other app.

**Only have a webcam?** You can skip everything about the iPhone: [use a normal webcam](#use-a-normal-webcam).

**On this page**

1. [What you need](#what-you-need)
2. [Install Velvet on your PC](#1-install-velvet-on-your-pc)
3. [Install Velvet on your iPhone](#2-install-velvet-on-your-iphone)
4. [Connect them](#3-connect-them)
5. [Use it in your apps](#4-use-it-in-your-apps)
6. [Make it look good](#make-it-look-good)
7. [Colour grading files (LUTs)](#colour-grading-files-luts)
8. [When something goes wrong](#when-something-goes-wrong)

![Velvet on a PC, showing a live 4K picture from an iPhone](images/velvet-live.png)

## Use a normal webcam

1. [Install Velvet on your PC](#1-install-velvet-on-your-pc).
2. In Velvet, open the **Device** list and pick your webcam. Its light comes on.
3. In Discord, Zoom or any other app, [pick the camera **Velvet**](#4-use-it-in-your-apps), not the webcam itself.

That's all. Everything under [Make it look good](#make-it-look-good) works, except *Picture quality*, *Focus* and the microphone, which belong to the iPhone. For sound, pick your webcam's microphone directly in your app.

## What you need

This list is for the iPhone. For a webcam you only need the PC.

- A PC with **Windows 11**. Windows 10 doesn't have the camera feature Velvet uses.
- An **iPhone** with iOS 16 or later.
- A **separate, free Apple ID**, to put the app on your iPhone. Don't use the one with your iCloud, photos and purchases; [here's why](#make-a-separate-apple-id).
- The **USB cable** that fits your iPhone. You need it once for installing; after that Wi-Fi works too.
- Two free programs on the PC: **iTunes**, so the PC can talk to the iPhone, and **[iloader](https://iloader.app)**, which puts Velvet on the iPhone. The steps below show where to get them.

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

Velvet isn't in the App Store. Instead, you put it on the iPhone from your PC with **iloader**, a free, open-source program that installs iPhone apps using a free Apple ID. You don't need a Mac and you don't need to jailbreak anything.

### Make a separate Apple ID

iloader has to sign in to Apple. We recommend a second, free Apple ID that you use only for this. Apple sometimes locks an account when a sign-in looks unusual, and this way your iCloud, photos and purchases aren't at stake.

Make one at [account.apple.com](https://account.apple.com) with an email address that isn't used for an Apple ID yet. **Stay signed in to iCloud on your iPhone with your normal Apple ID.** The new one is only for iloader.

### Get everything ready

1. **iTunes.** Install it from the [Microsoft Store](https://apps.microsoft.com/detail/9pb2mz1zmb1s) and open it once. iloader and Velvet's cable connection both need it.
2. **iloader.** Go to [iloader.app](https://iloader.app), download the Windows version and install it. Only use that site or [iloader's GitHub page](https://github.com/nab138/iloader/releases/latest); its makers warn that copies elsewhere aren't theirs. It works on Snapdragon PCs too.
3. **The Velvet iPhone app.** On the [latest release](https://github.com/velutinous/iphone-webcam/releases/latest), download the file ending in **unsigned.ipa**. Don't open it; just remember where it is.

### Put Velvet on the iPhone

4. Plug the iPhone into the PC with the cable and unlock it. Tap **Trust** and enter your passcode if it asks.
5. Open **iloader** and sign in with your **separate Apple ID**. Apple sends a 6-digit code, usually as a text message; type it into iloader.
   *If the sign-in fails, don't keep trying. Check the password on Apple's own site first.*
6. Under **iDevice**, select your iPhone. If it isn't there, click **Refresh Devices**.
7. Click **Import IPA** and choose the Velvet file. Keep the iPhone plugged in and unlocked until iloader says it's done. Velvet is now on your Home Screen, but it won't open yet.

### Allow it to run

You only do this the first time.

8. On the iPhone, open **Settings → General → VPN & Device Management**, tap the Apple ID you used in iloader and tap **Trust**.
9. Open **Settings → Privacy & Security → Developer Mode**, turn it on and restart. After the restart, unlock the iPhone and confirm. *This switch only appears after step 7.*
10. Open **Velvet**. Allow **Camera** and **Local Network** when it asks; it needs both.

### Every 7 days

Apple only lets apps installed with a free Apple ID run for 7 days. After that Velvet won't open. Plug in the iPhone, open iloader and do steps 6 and 7 again. You don't have to delete Velvet first, and your settings are kept on the PC.

### If iloader gives an error

| Problem | Try this |
|---|---|
| No devices found | Unlock the iPhone, use the cable and check that iTunes can see it. Then click **Refresh Devices**. |
| Sign-in fails | Check the password on Apple's own site. Accounts protected by a physical security key don't work; use a second Apple ID. |
| Apple says the account is locked | Stop signing in with iloader. Follow the message on your iPhone, or go to [iforgot.apple.com](https://iforgot.apple.com). [Apple explains the steps](https://support.apple.com/en-us/102640). |
| An error that mentions *anisette* | In iloader's settings, choose a different anisette server and try again. |
| Too many apps | A free Apple ID allows 3 of these apps on an iPhone. Delete one you don't use. |
| Something else | iloader often suggests a fix under the error. If not, email us the text of the error, without your Apple ID or password. |

Other tools work too. The [README](../README.md#install-on-iphone) describes Sideloadly and AltStore, which can renew the app for you.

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
- **Focus.** Click the picture to focus on that spot; Velvet keeps the focus there. Under **Focus** you can go back to *Automatic*, or choose *Manual* and use the near/far slider. This needs the same version of Velvet on the iPhone.
- **Background.** Blur the room, or pick a scene or your own picture instead. Click **+** to add one.
- **Studio light** brightens you from the side you choose. Start with a low strength. Backgrounds and light need the same version of Velvet on the iPhone.
- **Colour.** Pick a filter and lower its strength until it looks natural. 50 to 70 % is often enough. *Contrast*, *Saturation* and *Vignette* work with or without a filter.
- **Framing.** *Follow my face* keeps you in the middle; *Frame me* zooms in once.
- **Retouch** evens out red skin and softens it. A little goes a long way.
- **Looks.** Happy with it? Click the save button under **Looks** and name it, for example *Evening*. One click brings it all back.

### Put things on your picture

Under **Overlays**, click **Add** and pick a picture, text, a name tag, a clock, a countdown, a frame or an animated frame. You can also drop pictures and GIFs onto the preview.

| To | Do this |
|---|---|
| Move it | Drag it on the preview. It snaps to the middle and the edges; hold **Ctrl** to place it freely. |
| Resize it | Pull a corner. |
| Hide it for now | Click the eye in the list. |
| Put it in front or behind | Use the arrows below the list. |
| Delete it | Select it and press **Delete**. |

**Want a frame that moves?** Pick **Animated frame**, then a style: Hellfire, Magma, Neon tube, Neon waves, Storm, Black smoke, Cyber, Galaxy, Red ops or Toxic. Type your name to show it on a bar at the bottom. You can change the colour, brightness, speed and width. There can be one at a time, and it stays behind your other overlays. It needs a DirectX 11 graphics card.

**Going away for a moment?** Click **Be right back**. Your whole picture is covered until you click **I'm back**. Your microphone stays on, so mute it in your app.

### Use your iPhone's microphone

1. Install [VB-CABLE](https://vb-audio.com/Cable/) and restart your PC. It's a free program by VB-Audio that Windows needs for this.
2. In Velvet on your PC, open **Settings → Microphone** and turn on **Use iPhone microphone**.
3. Your iPhone asks for the microphone. Tap **Allow**.
4. In your video app, pick **CABLE Output** as the microphone. In Discord that's **User Settings → Voice & Video → Input Device**.

Speak, and the bar in Velvet moves. While it's on, your iPhone shows an orange dot. **Mute** in Velvet sends silence, but the iPhone keeps recording until you turn the microphone off.

### The Velvet badge

A small badge in the bottom right corner tells people you're using Velvet. It's on when you install the app, and the people you call can see it.

We'd love you to keep it. Velvet has no money for adverts, so this is how it grows, and everyone who finds it is one more person who doesn't have to pay a subscription for simple features.

Does it look backwards to you? Discord and some other apps flip your own view like a mirror. The people you call see it the right way round.

Rather not? Turn off **Velvet badge** at the bottom of the left panel. That's free, and nothing else changes.

## Colour grading files (LUTs)

A LUT is a small file that changes colours in a precise way. Film makers use them to give a video its look, and Velvet can use them on your webcam, at every size up to 4K. The files end in **.cube**.

**Add one**

1. Under **Colour**, click **+** and choose your `.cube` file, or drop it on the window.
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
| My webcam doesn't start | Close other apps that use it, and pick **Velvet** in them instead. In Windows: *Settings → Privacy & security → Camera*, and let desktop apps use it. Then unplug it and plug it back in. |
| "This PC is too slow for this effect" | Choose **720p**, or turn the background or blur off. |
| Discord keeps loading or stays black | Choose **4K → 1080p** or **1080p**, then switch the camera off and on in Discord. |
| My app doesn't list Velvet | Start Velvet first, then restart the app. |
| The picture stutters | Use the cable. On Wi-Fi, choose *Standard* quality and 1080p. |
| The iPhone gets hot | Tap the moon, take off the case, use 30 fps, and turn off the background and studio light. |
| Colours look wrong | Click **Reset** under **Colour**, and turn **Automatic colour** on. |
| Velvet won't open on the iPhone | The 7 days are over. [Install it again](#2-install-velvet-on-your-iphone). |

**Still stuck?** Email **[dev@noface.cc](mailto:dev@noface.cc?subject=Velvet)**. Say what you did, what happened, and which Windows and iPhone you have. In Velvet, *Help → Email support* fills in the technical details for you.

## Privacy

The picture, and the sound if you turn on the microphone, go straight from your iPhone to your PC, over your own Wi-Fi or cable. A webcam's picture never leaves the PC through Velvet. Velvet has no account, no ads and no servers. The only thing it adds to your picture is the [Velvet badge](#the-velvet-badge), if you leave it on.
