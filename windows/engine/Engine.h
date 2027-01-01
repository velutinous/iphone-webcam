#pragma once

// The engine behind the C API (VelvetEngine.h). Engine.cpp has the connections and the settings,
// PictureFeed.cpp what happens to every picture.

#include <winsock2.h>
#include <windows.h>
#include <mfvirtualcamera.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "VelvetEngine.h"
#include "DeviceBrowser.h"
#include "Effects.h"
#include "PersonFinder.h"
#include "FrameWriter.h"
#include "GpuDevice.h"
#include "MicOutput.h"
#include "VideoEffects.h"
#include "WebcamList.h"
#include "WebcamReader.h"

class Engine
{
    friend class PictureFeed; // uses the settings and the output below

public:
    // Tests change these; Velvet itself doesn't.
    struct Options
    {
        WebcamDevices webcams;
        std::wstring modelFolder; // of the person finder; empty = where this DLL is
        bool effects = true;      // false: as on a PC whose graphics card can't do them
    };
    Engine() = default;
    explicit Engine(Options options) : m_options(std::move(options)) {}

    HRESULT Initialize();
    HRESULT StartVirtualCamera();
    void Shutdown();

    void Connect(const std::wstring& name, const std::wstring& address, uint16_t port);
    void ConnectWebcam(const Webcam& webcam, bool hasTwin = false);
    std::optional<Webcam> ConnectedWebcam();
    void Disconnect();
    void SetAutoReconnect(bool enabled) { m_autoReconnect = enabled; }
    void SetHardwareDecode(bool enabled) { m_hardwareDecode = enabled; }
    void SetTransform(bool mirror, bool rotate180)
    {
        m_mirror = mirror;
        m_rotate180 = rotate180;
        m_writer.SetTransform(mirror, rotate180); // used by the CPU fallback path
    }
    void SetPreviewEnabled(bool enabled) { m_writer.SetPreviewEnabled(enabled); }
    void SetAutoFraming(bool enabled, float tightness)
    {
        m_tightness = std::clamp(tightness, 0.0f, 1.0f);
        if (enabled)
        {
            m_framingMode = static_cast<int>(FramingMode::Follow);
            m_frameOncePending = false;
        }
        else if (m_framingMode == static_cast<int>(FramingMode::Follow))
        {
            m_framingMode = static_cast<int>(FramingMode::Off);
        }
    }
    void FrameOnce()
    {
        m_frameOnceTick = GetTickCount64();
        m_frameOncePending = true;
    }
    void ResetFraming()
    {
        m_frameOncePending = false;
        m_framingMode = static_cast<int>(FramingMode::Off);
    }
    void SetRetouch(float redness, float smoothing)
    {
        m_redness = std::clamp(redness, 0.0f, 1.0f);
        m_smoothing = std::clamp(smoothing, 0.0f, 1.0f);
    }
    void SetLut(std::shared_ptr<const ColorLut> lut)
    {
        std::lock_guard lock(m_colorLock);
        m_lut = std::move(lut);
    }
    void SetBadge(bool show) { m_badge = show; }
    bool SetOverlay(const uint8_t* bgra, int32_t width, int32_t height, int32_t stride) { return m_overlay.Set(bgra, width, height, stride); }
    void SetAnimatedFrame(const AnimatedFrame& frame, float speed)
    {
        std::lock_guard lock(m_colorLock);
        m_frame = frame;
        m_frameSpeed = speed;
    }

    void SetColor(const ColorSettings& color)
    {
        std::lock_guard lock(m_colorLock);
        m_color = color;
    }
    HRESULT SetFormats(const vcam::CameraFormat& capture, const vcam::CameraFormat& output);
    void SetPicture(const VELVET_PICTURE& picture);
    void SetBackgroundBlur(int32_t strength);
    void SetBackground(std::shared_ptr<const BackgroundImage> image);
    void SetLight(const LightSettings& light);
    bool IsOutlineMissing();
    bool IsEffectTooSlow() const { return m_effectTooSlow; }
    void SetFocus(int32_t distance);
    bool FocusAt(float x, float y);
    void SetMicrophone(bool enabled, bool muted);
    void GetMicrophone(VELVET_MIC* mic);

    int32_t GetDevices(VELVET_DEVICE* devices, int32_t capacity);
    std::vector<Webcam> Webcams() { return m_webcams.Snapshot(); }
    void RefreshDevices() { m_browser.Refresh(); }
    void GetStatus(VELVET_STATUS* status);
    int64_t GetPreview(uint8_t* bgra, int32_t stride, int64_t last) { return m_writer.CopyPreview(bgra, stride, last); }

private:
    void WorkerLoop();
    std::wstring Stream(SOCKET s);
    std::wstring StreamWebcam(WebcamReader& reader, const Webcam& wanted, uint64_t generation);
    void CloseConnectionLocked();
    void EndConnectionLocked(std::unique_lock<std::mutex>& lock, const std::wstring& reason, uint64_t generation);
    void ResetStatsLocked();
    static uint64_t Pack(const vcam::CameraFormat& format)
    {
        return (uint64_t(format.width) << 32) | (uint64_t(format.height) << 16) | format.fps;
    }
    vcam::CameraFormat OutputFormat() const { return Unpack(m_outputFormat); }   // what the virtual camera offers
    vcam::CameraFormat CaptureFormat() const { return Unpack(m_captureFormat); } // what the iPhone streams
    static vcam::CameraFormat Unpack(uint64_t packed)
    {
        return { static_cast<uint32_t>(packed >> 32), static_cast<uint32_t>((packed >> 16) & 0xFFFF), static_cast<uint32_t>(packed & 0xFFFF) };
    }
    static bool SendFormatCommand(SOCKET s, const vcam::CameraFormat& format);
    static bool SendPictureCommand(SOCKET s, const VELVET_PICTURE& picture);
    static bool SendBlurCommand(SOCKET s, int32_t strength);
    static bool SendOutlineCommand(SOCKET s, bool wanted);
    static bool SendFocusCommand(SOCKET s, int32_t distance);
    static bool SendMicCommand(SOCKET s, bool wanted);
    HRESULT CreateCameraLocked();
    void CameraMaintenanceLoop();

    std::mutex m_lock;
    std::condition_variable m_cv;
    bool m_initialized = false;
    bool m_stopping = false;
    std::thread m_worker;

    bool m_hasTarget = false;
    std::wstring m_targetName;
    std::wstring m_targetAddress;
    uint16_t m_targetPort = 0;
    uint64_t m_generation = 0;
    SOCKET m_socket = INVALID_SOCKET;
    bool m_targetIsWebcam = false; // then its name is also m_targetName
    std::wstring m_targetWebcamId;
    bool m_targetHasTwin = false; // another webcam with its name was seen beside it; stays until another is chosen
    std::shared_ptr<WebcamReader> m_webcam;   // while one is being opened or used
    std::optional<Webcam> m_connectedWebcam;  // once it sends pictures
    Options m_options;
    WebcamList m_webcams;
    std::atomic<bool> m_effectTooSlow{ false };
    PersonFinder m_people; // used by the worker thread only, like the next one
    bool m_peopleReady = false;
    std::atomic<bool> m_peopleFailed{ false }; // it couldn't be started for this webcam

    std::atomic<bool> m_autoReconnect{ true };
    std::atomic<bool> m_hardwareDecode{ true };
    std::atomic<bool> m_mirror{ false };
    std::atomic<bool> m_badge{ false };
    OverlaySlot m_overlay;
    std::atomic<bool> m_rotate180{ false };
    std::atomic<int> m_framingMode{ static_cast<int>(FramingMode::Off) };
    std::atomic<bool> m_frameOncePending{ false };
    std::atomic<ULONGLONG> m_frameOnceTick{ 0 };
    std::atomic<float> m_tightness{ 0.5f };
    std::atomic<float> m_redness{ 0.0f };
    std::atomic<float> m_smoothing{ 0.0f };
    std::mutex m_colorLock; // m_lut and m_color
    std::shared_ptr<const ColorLut> m_lut;
    ColorSettings m_color;
    AnimatedFrame m_frame; // under m_colorLock, like the speed
    float m_frameSpeed = 1;
    void OutlineNeedChanged(bool before);
    bool NeedsPeople() const { return NeedsOutline() || m_blur > 0; } // for a webcam; also under m_colorLock
    bool NeedsOutline() const { return m_background || m_light.on(); } // under m_colorLock
    LightSettings m_light;                               // under m_colorLock, like the next four
    std::shared_ptr<const BackgroundImage> m_background;
    std::shared_ptr<const BackgroundImage> m_leaving;    // still shown until the iPhone's blurred frames arrive
    ULONGLONG m_leavingSince = 0;
    ULONGLONG m_outlineExpectedSince = 0; // 0: not needed, not streaming, or outlines do arrive
    NormRect m_shownCrop; // part of the iPhone's picture on screen; also under m_colorLock
    // width << 32 | height << 16 | fps
    std::atomic<uint64_t> m_outputFormat{ Pack(vcam::DefaultFormat) };
    std::atomic<uint64_t> m_captureFormat{ Pack(vcam::DefaultFormat) };

    VELVET_PICTURE m_picture{ 0, 50, 0, -1, 0, 0 };
    int32_t m_blur = 0; // changed under m_lock and m_colorLock, so either is enough to read it
    int32_t m_focus = -1;

    std::mutex m_micLock; // starting and stopping m_mic; taken before m_lock, never by the sound thread
    MicOutput m_mic;
    bool m_micWanted = false; // the setting is on and the cable is there; under m_lock
    std::atomic<bool> m_micEnabled{ false };
    std::atomic<bool> m_micDenied{ false };
    std::atomic<ULONGLONG> m_lastAudioTick{ 0 };

    VELVET_STATE m_state = VELVET_STATE_IDLE;
    std::wstring m_message = L"Not connected";
    std::wstring m_decoder;
    bool m_hardwareActive = false;
    int32_t m_width = 0, m_height = 0, m_fps = 0, m_kbps = 0;
    int32_t m_faces = -1;

    Microsoft::WRL::ComPtr<IMFVirtualCamera> m_camera;
    vcam::CameraFormat m_cameraFormat{}; // format the registered camera was created with
    std::thread m_cameraThread;
    DeviceBrowser m_browser;
    FrameWriter m_writer;
    std::unique_ptr<GpuDevice> m_gpu; // null when no usable GPU
    VideoEffects m_effects;
    FaceTracker m_tracker;
};
