# iPhone microphone: design

**Why:** use the iPhone's microphone in Discord and other apps, together with its camera.

**What the user sees:** a "Microphone" page in the settings.

- Use iPhone microphone, off by default
- Mute, and a level meter
- A line that says what's going on: VB-CABLE is missing, waiting for the iPhone, microphone not
  allowed on the iPhone, or working
- In Discord they pick **CABLE Output** as the input device

**Constraints**

- Windows has no supported way for an ordinary app to create a microphone; that takes a signed driver.
  So the sound is played into VB-CABLE, a separate free program that the user installs. It isn't
  bundled with Velvet.
- Never play into anything but VB-CABLE. Speakers would echo.
- The iPhone only records while the PC asks, and the PC only asks while the setting is on and VB-CABLE
  is there.
- Old iPhone apps must ignore the new command, and old PC apps must never be sent sound.
- Sound must not fall behind the picture. When too much has piled up, skip ahead.
- With the setting off, everything works exactly as before.

**Non-goals:** our own audio driver, noise removal (Discord has it), choosing between the iPhone's
microphones, sound from the PC to the iPhone.

**Protocol**

- PC to iPhone: `'A'`, then `0x80 | 0...1`: microphone off or on. Sent on every connection, last.
- iPhone to PC: message type 4: 48 kHz mono, signed 16-bit little-endian samples. An empty one means
  the user didn't allow the microphone.

**Approaches**

1. Play into VB-CABLE (chosen): works today, also on ARM64; costs one extra install.
2. Our own virtual microphone driver: nothing extra to install, but it needs a paid certificate and
   Microsoft's signing, and a mistake in a driver can crash the PC.
3. Sound straight from the iPhone app to Discord: not possible, iOS and Discord offer no way in.

**Our calls**

- Uncompressed sound: under 0.8 Mbit/s, next to 10 or more for video, and no delay from a codec.
- The microphone joins the existing capture session. Switching it on or off may make the picture skip
  for a moment, and a phone call pauses the picture too while the microphone is on.
- Mute happens on the PC, so it's instant. The iPhone keeps recording and shows its orange dot.
- "Be right back" leaves the microphone on, as its text already says.
