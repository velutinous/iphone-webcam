#pragma once

// C API of VelvetEngine.dll, used by the WPF desktop app (P/Invoke) and the CLI.
// All functions are thread-safe. Strings are UTF-16.

#include <windows.h>
#include <stdint.h>

#ifdef VELVET_EXPORTS
#define VELVET_API extern "C" __declspec(dllexport)
#else
#define VELVET_API extern "C" __declspec(dllimport)
#endif

enum VELVET_STATE : int32_t
{
    VELVET_STATE_IDLE = 0,         // no phone selected
    VELVET_STATE_CONNECTING = 1,
    VELVET_STATE_STREAMING = 2,
    VELVET_STATE_RECONNECTING = 3, // connection lost or failed; retrying
};

enum VELVET_CAMERA : int32_t
{
    VELVET_CAMERA_UNAVAILABLE = 0, // not registered (source DLL not installed or not Windows 11)
    VELVET_CAMERA_READY = 1,       // registered, no app is using it
    VELVET_CAMERA_IN_USE = 2,      // an app is reading frames
};

#pragma pack(push, 8)
struct VELVET_STATUS
{
    int32_t state;          // VELVET_STATE
    int32_t camera;         // VELVET_CAMERA
    int32_t width;          // decoded stream size
    int32_t height;
    int32_t fps;            // decoded frames in the last second
    int32_t bitrateKbps;    // received bitrate in the last second
    int32_t hardwareDecode; // 1 when decoding on the GPU
    int32_t source;         // 0 = iPhone, 1 = webcam; address is "webcam" for one
    wchar_t deviceName[128];
    wchar_t address[64];
    wchar_t decoder[128];   // GPU adapter name or "CPU (software)"
    wchar_t message[256];   // human-readable status / last error
    int32_t faces;            // faces currently detected by the iPhone; -1 if the phone doesn't send face data
    int32_t effectsAvailable; // 1 when auto-framing and retouching are available (GPU effects pipeline ready)
    int32_t framing;          // VELVET_FRAMING
    int32_t reserved2;
};

enum VELVET_FRAMING : int32_t
{
    VELVET_FRAMING_OFF = 0,     // full picture
    VELVET_FRAMING_FOLLOW = 1,  // auto-framing follows the face(s)
    VELVET_FRAMING_HOLD = 2,    // framed once on demand, crop is kept
    VELVET_FRAMING_PENDING = 3, // waiting for a face to frame on demand
};

enum VELVET_MIC_STATE : int32_t
{
    VELVET_MIC_OFF = 0,
    VELVET_MIC_NO_CABLE = 1,    // VB-CABLE isn't installed (or is switched off in Windows)
    VELVET_MIC_WAITING = 2,     // no sound from the iPhone: not connected, or its app is too old
    VELVET_MIC_NOT_ALLOWED = 3, // the user has to allow the microphone on the iPhone
    VELVET_MIC_ON = 4,
};

struct VELVET_MIC
{
    int32_t state; // VELVET_MIC_STATE
    float level;   // loudest sound since the last call, 0..1; 0 while muted
};

struct VELVET_DEVICE
{
    wchar_t name[128];      // Bonjour instance name, e.g. "Lev's iPhone"
    wchar_t address[64];    // IPv4
    uint16_t port;
};

struct VELVET_WEBCAM
{
    wchar_t name[128];
    wchar_t id[512]; // Windows' ID of the device and the port it's in
};

// Picture settings applied by the iPhone's camera. Values outside the ranges are clamped.
struct VELVET_PICTURE
{
    int32_t quality;        // 0 = standard, 1 = high, 2 = maximum (more data per frame)
    int32_t brightness;     // 0..100, 50 = neutral
    int32_t lockBrightness; // 1 = keep the current exposure
    int32_t warmth;         // 0 (cool)..100 (warm), negative = automatic
    int32_t lockFocus;      // 1 = keep the current focus
    int32_t lens;           // 0 = main, 1 = ultra-wide, 2 = telephoto
};
#pragma pack(pop)

constexpr int32_t VELVET_PREVIEW_WIDTH = 960;
constexpr int32_t VELVET_PREVIEW_HEIGHT = 540;

// Starts Media Foundation, networking and phone discovery. Call once before anything else.
VELVET_API HRESULT __stdcall VELVET_Initialize();
// Registers the "Velvet" virtual camera for this session (removed again on shutdown).
VELVET_API HRESULT __stdcall VELVET_StartVirtualCamera();
VELVET_API void __stdcall VELVET_Shutdown();

// Connects to a phone. name may be empty; when set, the engine follows the phone if its IP changes.
// The address "usb" means the iPhone on the USB cable (iTunes has to be running).
VELVET_API void __stdcall VELVET_Connect(const wchar_t* name, const wchar_t* address, uint16_t port);
VELVET_API void __stdcall VELVET_Disconnect();

// Uses a webcam instead of an iPhone. If no webcam has this ID (any more), the only one with this name is used,
// unless hasTwin: another one with the same name was there too, so it could be the wrong one.
// What the iPhone's camera does (VELVET_SetPicture, VELVET_SetFocus and so on) has no effect on it.
VELVET_API void __stdcall VELVET_ConnectWebcam(const wchar_t* name, const wchar_t* id, BOOL hasTwin);
// The webcam that is really open, for remembering it. FALSE: none.
VELVET_API BOOL __stdcall VELVET_GetConnectedWebcam(VELVET_WEBCAM* webcam);

VELVET_API void __stdcall VELVET_SetAutoReconnect(BOOL enabled);
VELVET_API void __stdcall VELVET_SetHardwareDecode(BOOL enabled); // applies on the next connection
VELVET_API void __stdcall VELVET_SetTransform(BOOL mirror, BOOL rotate180);
VELVET_API void __stdcall VELVET_SetPreviewEnabled(BOOL enabled);
// Auto-framing: smoothly crops/zooms to keep the detected face(s) framed.
// tightness 0..1: 0 = wide (head and shoulders), 1 = tight (head fills the frame).
// Also sets the tightness used by VELVET_FrameOnce. Disabling it returns to the full picture.
VELVET_API void __stdcall VELVET_SetAutoFraming(BOOL enabled, float tightness);
// On-demand framing: frames the current face(s) once and keeps that crop (stops auto-framing).
// If no face is visible yet, waits up to 3 seconds for one.
VELVET_API void __stdcall VELVET_FrameOnce();
// Back to the full picture (stops auto-framing and on-demand framing).
VELVET_API void __stdcall VELVET_ResetFraming();
// Face retouching, each 0..1 (0 = off): reduce redness of the skin, smooth the skin.
VELVET_API void __stdcall VELVET_SetRetouch(float redness, float smoothing);
// Colour filters. Built-in filters are numbered from 1; GetFilterName returns NULL past the last one.
VELVET_API const wchar_t* __stdcall VELVET_GetFilterName(int32_t id);
// Uses a built-in filter (0 = none), or a colour table from a .cube file. If a file can't be used,
// the current filter stays, FALSE is returned and error gets a message for the user.
VELVET_API BOOL __stdcall VELVET_SetFilter(int32_t id);
VELVET_API BOOL __stdcall VELVET_SetFilterFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity);
// Checks a .cube file without using it.
VELVET_API BOOL __stdcall VELVET_CheckFilterFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity);
// strength 0..1: how much of the filter to use; contrast and saturation -1..1 (0 = unchanged);
// vignette 0..1: darker corners.
VELVET_API void __stdcall VELVET_SetColor(float strength, float contrast, float saturation, float vignette);
// Shows a small "Velvet" badge in the bottom right corner of the picture (off by default).
VELVET_API void __stdcall VELVET_SetBadge(BOOL show);
// Format the iPhone streams and the virtual camera offers. Supported: 3840x2160@30, 1920x1080@60/30,
// 1280x720@60/30. Apps that already use the camera get the new format after reopening it.
VELVET_API HRESULT __stdcall VELVET_SetOutputFormat(int32_t width, int32_t height, int32_t fps);
// Same, but the iPhone streams captureWidth x captureHeight and the picture is scaled to width x height
// for the virtual camera. Both must be supported formats.
VELVET_API HRESULT __stdcall VELVET_SetFormats(int32_t captureWidth, int32_t captureHeight, int32_t width, int32_t height, int32_t fps);

// Remembered and sent to the iPhone now and on every connection (iPhone app 1.3 and older ignore it).
VELVET_API void __stdcall VELVET_SetPicture(const VELVET_PICTURE* picture);

// Manual focus, 0 (near)..100 (far); negative = the iPhone focuses (see VELVET_PICTURE::lockFocus).
// Remembered and sent like the picture settings.
VELVET_API void __stdcall VELVET_SetFocus(int32_t distance);
// Focuses once on a point of the picture as shown (0..1 from the top left) and keeps that focus.
// Returns FALSE if no iPhone is connected. Not remembered.
VELVET_API BOOL __stdcall VELVET_FocusAt(float x, float y);

// Blurs everything behind the people in the picture, 0 (off)..100. The iPhone does the work; for a webcam
// this PC does.
// Remembered and sent like the picture settings.
VELVET_API void __stdcall VELVET_SetBackgroundBlur(int32_t strength);

// Shows a picture instead of the room, behind the people in the iPhone's picture. Built-in scenes are
// numbered from 1; GetBackgroundName returns NULL past the last one. The iPhone finds the people; a
// frame it can't do that for shows only the background. 0 = the room again; when switching to blur,
// set the blur first: the background then stays until blurred frames arrive.
VELVET_API const wchar_t* __stdcall VELVET_GetBackgroundName(int32_t id);
VELVET_API BOOL __stdcall VELVET_SetBackground(int32_t id);
// Same with a picture file. If it can't be used, nothing changes, FALSE is returned and error gets a
// message for the user.
VELVET_API BOOL __stdcall VELVET_SetBackgroundFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity);
// Checks a picture file without using it.
VELVET_API BOOL __stdcall VELVET_CheckBackgroundFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity);
// Studio light on the people only. direction as seen in the finished picture: 0 = off, 1 = from the left,
// 2 = from the front, 3 = from the right; strength 0..1; warmth -1 (cool)..1 (warm). Needs the outline
// from the iPhone, like a background.
VELVET_API void __stdcall VELVET_SetLight(int32_t direction, float strength, float warmth);
// TRUE when a background or the light is on, but the iPhone app is too old to say where the people are.
// For a webcam, which this PC does it for: TRUE when background, blur or light is on and that can't be started.
VELVET_API BOOL __stdcall VELVET_IsOutlineMissing();
// TRUE when background or blur on a webcam makes the picture jerky, because this PC is too slow for it.
VELVET_API BOOL __stdcall VELVET_IsEffectTooSlow();

// Lays a see-through picture over the finished one, under the badge. It is stretched to the whole output
// and never mirrored, turned, zoomed or coloured with the camera's picture. Premultiplied BGRA, top row
// first, at most 3840x2160; copied before returning. NULL or 0x0 = no overlay. Returns FALSE and keeps
// the current overlay if the arguments make no sense or there isn't enough memory.
VELVET_API BOOL __stdcall VELVET_SetOverlay(const uint8_t* bgra, int32_t width, int32_t height, int32_t stride);

// Puts a moving frame around the finished picture, under the overlay. style: 0 = off, 1 = Hellfire, 2 = Magma,
// 3 = Neon tube, 4 = Neon waves, 5 = Storm, 6 = Black smoke, 7 = Cyber, 8 = Galaxy, 9 = Red ops, 10 = Toxic.
// strength 0.2..1.5, speed 0.1..3, size 0.5..1.5 (1 = normal for all three); rgb = 0xRRGGBB. nameBar leaves room for a
// name at the bottom, which the overlay has to write. Needs the graphics card; without it there is no frame.
VELVET_API void __stdcall VELVET_SetAnimatedFrame(int32_t style, float strength, float speed, float size, uint32_t rgb, BOOL nameBar);

// Plays the iPhone's microphone into VB-CABLE, a separate program, so apps can use it as their microphone.
// Never plays into anything else. Off by default. Muting is instant; the iPhone keeps recording.
VELVET_API void __stdcall VELVET_SetMicrophone(BOOL enabled, BOOL muted);
VELVET_API void __stdcall VELVET_GetMicrophone(VELVET_MIC* mic);

// Copies up to capacity discovered phones; returns the total number found.
VELVET_API int32_t __stdcall VELVET_GetDevices(VELVET_DEVICE* devices, int32_t capacity);
// Copies up to capacity webcams; returns the total number. Doesn't open any, and never waits: the list is
// filled a moment after VELVET_Initialize and then kept up to date.
VELVET_API int32_t __stdcall VELVET_GetWebcams(VELVET_WEBCAM* webcams, int32_t capacity);
// Clears the device list and restarts discovery.
VELVET_API void __stdcall VELVET_RefreshDevices();

VELVET_API void __stdcall VELVET_GetStatus(VELVET_STATUS* status);

// Copies the latest preview (VELVET_PREVIEW_WIDTH x VELVET_PREVIEW_HEIGHT, BGRA32) if it is newer
// than lastFrameId. Returns the id of the copied frame, or 0 if nothing new was copied.
VELVET_API int64_t __stdcall VELVET_GetPreviewFrame(uint8_t* bgra, int32_t stride, int64_t lastFrameId);
