# Picture quality settings: design

**Why:** look better on video calls. The app only offers resolution and frame rate; compression is
fixed for Wi-Fi, only the main lens is used, and exposure, colour and focus are always automatic.

**What the user sees:** a "Picture quality" section in the desktop app's left panel:

- Quality: Standard (as today), High, Maximum (the higher two are meant for a USB cable)
- Brightness slider, plus "Lock brightness"
- Automatic colour on/off, plus a cool-to-warm slider when off
- Lock focus on/off
- Lens: Main, Ultra-wide, Telephoto
- Reset to defaults. Settings are remembered and sent again on every connection.

**Constraints:** defaults must look exactly like 1.3.0. An older iPhone app must ignore the new
command safely. A lens the phone doesn't have falls back to Main; the front camera ignores Lens.

**Non-goals:** HDR, HEVC, manual shutter/ISO, per-app profiles.

**Approaches:**
1. Control the iPhone camera itself (chosen): real exposure, colour and lens changes, no quality loss.
2. Adjust the picture on the PC: no phone update, but it can't recover detail, focus or change lens.
