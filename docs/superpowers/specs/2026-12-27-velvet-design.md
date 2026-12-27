# Velvet: design

**Goal:** make the project its owner's own app, with its own name, logo and features.

**Name and identity.** Velvet everywhere the user sees a name: apps, camera, installer, tray. New camera
CLSID, installer AppId, Bonjour type and iPhone bundle ID, so it installs next to iPhone Webcam instead of
half-replacing it. Settings are copied from iPhone Webcam on the first start. The licence and the credit
to liamniou/iphone-webcam stay.

**Cable.** The engine speaks usbmux itself (address `usb`), instead of a separate Node.js tunnel. "iPhone on
the cable" is always in the device list; if something is missing (iTunes, phone, app) the status says
what to do. The desktop app opens iTunes when the cable is chosen and its service isn't running.

**Looks.** A look stores quality, lens, brightness, colour, locks, blur, following, tightness and retouch.
Not stored: resolution, mirror/rotate (they belong to the setup, not the picture) and a "Frame me" crop.
Changing a setting by hand deselects the look; it is not modified until saved again.

**Background blur.** Done on the iPhone with Vision person segmentation, before encoding.
Alternative considered: segmentation on the PC. Rejected: needs a model per architecture and costs PC power.
If a frame can't be blurred it is dropped, never sent sharp.
