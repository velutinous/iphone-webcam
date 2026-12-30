# Animated frames

**Why:** the user wants the look of streaming overlays, but moving: flames over black, neon, lightning. It has to work in every video app and not add to the lag they have had.

**What people see:** Overlays → Add → Animated frame. Ten styles: Hellfire, Magma, Neon tube, Neon waves, Storm, Black smoke, Cyber, Galaxy, Red ops, Toxic. Colour, brightness, speed, width, and an optional name on a bar at the bottom.

## Approaches

| Way | For | Against |
|---|---|---|
| **Drawn live by the graphics card** (picked) | Smooth, never visibly loops, any colour and size, no footage or licences | Shader work |
| Video clips on black | Can look more real | Larger app, licences, a second video decoder |
| GIFs | Already work | At most 15 pictures a second, rough edges |

## Rules

- One at a time, under all other overlays. "Be right back" always hides it, and then it isn't drawn at all.
- Off means no extra work.
- Never mirrored, zoomed or coloured with the camera's picture.
- The face stays clear: nothing is drawn in the middle.
- Drawn at 1080p at most, also for a 4K camera.
- Each style is compiled on another thread the first time it's used. The picture goes on without the frame meanwhile.
- If the graphics card can't do it, the picture is shown without a frame.
- The styles are original. The user's link was only for the general look.

## Parts

- `engine/AnimatedFrame.h`: settings and the shader. `VideoEffects::DrawFrame` draws it into a texture that the main pass lays over the picture.
- `VELVET_SetAnimatedFrame` in the C API. The engine keeps the time.
- `OverlayKind.Animated` in the desktop app. The app writes the name, as part of its overlay picture.
- `tools/FrameTest.cpp`: checks and timing.
