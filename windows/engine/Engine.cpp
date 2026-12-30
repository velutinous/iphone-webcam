// VelvetEngine: connection management, decoding, virtual camera and preview behind a C API.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mfapi.h>
#include <mfvirtualcamera.h>
#include <wrl/client.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "VelvetEngine.h"
#include "DeviceBrowser.h"
#include "Effects.h"
#include "FrameWriter.h"
#include "GpuDevice.h"
#include "H264Decoder.h"
#include "MicOutput.h"
#include "UsbMux.h"
#include "VideoEffects.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr uint8_t MessageVideo = 1;
    constexpr uint8_t MessageFaces = 2;
    constexpr uint8_t MessageOutline = 3; // belongs to the next video message
    constexpr uint8_t MessageAudio = 4;   // empty: the microphone isn't allowed on the iPhone
    constexpr uint8_t RequestKeyFrame = 'K';
    constexpr uint32_t MaxMessageSize = 16 * 1024 * 1024;
    constexpr auto ReconnectDelay = std::chrono::seconds(2);
    constexpr ULONGLONG FaceDataMaxAgeMs = 1000;
    constexpr ULONGLONG FrameOnceTimeoutMs = 3000;
    constexpr uint8_t MaxFacesPerMessage = 8;
    constexpr ULONGLONG LeaveBackgroundMs = 500;
    constexpr ULONGLONG OutlineExpectedMs = 3000;
    constexpr ULONGLONG AudioMaxAgeMs = 1000;

    template <size_t N>
    void CopyString(wchar_t (&dst)[N], const std::wstring& src)
    {
        wcsncpy_s(dst, src.c_str(), _TRUNCATE);
    }

    // Runs a function on a temporary MTA thread (the virtual camera object must live in the MTA,
    // while the WPF caller is an STA thread).
    template <typename F>
    void RunOnMta(F&& function)
    {
        std::thread([&] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            function();
            CoUninitialize();
        }).join();
    }

    bool ReadExact(SOCKET s, uint8_t* buffer, size_t length)
    {
        while (length > 0)
        {
            int received = recv(s, reinterpret_cast<char*>(buffer), static_cast<int>(std::min<size_t>(length, 1 << 20)), 0);
            if (received <= 0) return false;
            buffer += received;
            length -= received;
        }
        return true;
    }

    void TuneSocket(SOCKET s)
    {
        BOOL noDelay = TRUE;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        DWORD recvTimeout = 5000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&recvTimeout), sizeof(recvTimeout));
        int recvBuffer = 8 * 1024 * 1024;
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&recvBuffer), sizeof(recvBuffer));
    }

    SOCKET ConnectSocket(const std::wstring& address, uint16_t port)
    {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (InetPtonW(AF_INET, address.c_str(), &addr.sin_addr) != 1) return INVALID_SOCKET;

        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return s;

        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        fd_set writeSet, errorSet;
        FD_ZERO(&writeSet); FD_SET(s, &writeSet);
        FD_ZERO(&errorSet); FD_SET(s, &errorSet);
        timeval timeout{ 3, 0 };
        if (select(0, nullptr, &writeSet, &errorSet, &timeout) <= 0 || FD_ISSET(s, &errorSet))
        {
            closesocket(s);
            return INVALID_SOCKET;
        }
        nonBlocking = 0;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        return s;
    }
}

class Engine
{
public:
    HRESULT Initialize();
    HRESULT StartVirtualCamera();
    void Shutdown();

    void Connect(const std::wstring& name, const std::wstring& address, uint16_t port);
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
    void SetFocus(int32_t distance);
    bool FocusAt(float x, float y);
    void SetMicrophone(bool enabled, bool muted);
    void GetMicrophone(VELVET_MIC* mic);

    int32_t GetDevices(VELVET_DEVICE* devices, int32_t capacity);
    void RefreshDevices() { m_browser.Refresh(); }
    void GetStatus(VELVET_STATUS* status);
    int64_t GetPreview(uint8_t* bgra, int32_t stride, int64_t last) { return m_writer.CopyPreview(bgra, stride, last); }

private:
    void WorkerLoop();
    std::wstring Stream(SOCKET s);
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
    int32_t m_blur = 0;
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

    ComPtr<IMFVirtualCamera> m_camera;
    vcam::CameraFormat m_cameraFormat{}; // format the registered camera was created with
    std::thread m_cameraThread;
    DeviceBrowser m_browser;
    FrameWriter m_writer;
    std::unique_ptr<GpuDevice> m_gpu; // null when no usable GPU
    VideoEffects m_effects;
    FaceTracker m_tracker;
};

HRESULT Engine::Initialize()
{
    std::lock_guard lock(m_lock);
    if (m_initialized) return S_OK;

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return HRESULT_FROM_WIN32(WSAGetLastError());
    HRESULT hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) return hr;

    // GPU decoding and effects are optional: without them the engine decodes on the CPU and
    // skips auto-framing/retouching.
    auto gpu = std::make_unique<GpuDevice>();
    if (SUCCEEDED(gpu->Create()))
    {
        m_gpu = std::move(gpu);
        vcam::CameraFormat format = OutputFormat();
        if (FAILED(m_effects.Initialize(m_gpu.get(), format.width, format.height)))
        {
            OutputDebugStringW(L"VelvetEngine: effects pipeline unavailable\n");
        }
    }

    m_browser.Start();
    m_stopping = false;
    m_worker = std::thread([this] { WorkerLoop(); });
    m_initialized = true;
    return S_OK;
}

HRESULT Engine::StartVirtualCamera()
{
    std::lock_guard lock(m_lock);
    if (!m_initialized) return E_UNEXPECTED;
    if (m_camera) return S_OK;

    // The camera source reads the format when an app opens the camera.
    if (!vcam::WriteCameraFormat(OutputFormat()))
    {
        OutputDebugStringW(L"VelvetEngine: couldn't write the camera format file\n");
    }

    HRESULT hr = CreateCameraLocked();
    m_writer.SetPublishEnabled(SUCCEEDED(hr));
    if (SUCCEEDED(hr))
    {
        m_cameraThread = std::thread([this] { CameraMaintenanceLoop(); });
    }
    return hr;
}

HRESULT Engine::CreateCameraLocked()
{
    HRESULT hr = E_FAIL;
    RunOnMta([&] {
        if (m_camera)
        {
            m_camera->Remove();
            m_camera->Shutdown();
            m_camera.Reset();
        }
        ComPtr<IMFVirtualCamera> camera;
        hr = MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource,
                                   MFVirtualCameraLifetime_Session,
                                   MFVirtualCameraAccess_CurrentUser,
                                   vcam::FriendlyName,
                                   vcam::CLSID_VelvetSourceString,
                                   nullptr, 0, &camera);
        if (SUCCEEDED(hr)) hr = camera->Start(nullptr);
        if (SUCCEEDED(hr)) m_camera = camera;
    });
    if (SUCCEEDED(hr)) m_cameraFormat = OutputFormat();
    return hr;
}

void Engine::CameraMaintenanceLoop()
{
    // The Frame Server keeps the camera source (and so its format) for as long as the camera is
    // registered. After a format change, re-register the camera once no app is using it, so the
    // next app that opens it gets the new format.
    std::unique_lock lock(m_lock);
    while (!m_stopping)
    {
        m_cv.wait_for(lock, std::chrono::milliseconds(500));
        if (m_stopping || !m_camera || OutputFormat() == m_cameraFormat) continue;
        lock.unlock();
        bool inUse = m_writer.IsCameraInUse();
        lock.lock();
        if (inUse || m_stopping || OutputFormat() == m_cameraFormat) continue;
        if (FAILED(CreateCameraLocked()))
        {
            OutputDebugStringW(L"VelvetEngine: re-registering the virtual camera failed\n");
            m_writer.SetPublishEnabled(m_camera != nullptr);
            m_cameraFormat = OutputFormat(); // don't retry in a loop
        }
    }
}

bool Engine::SendFormatCommand(SOCKET s, const vcam::CameraFormat& format)
{
    // 'F' | uint16 BE width | uint16 BE height | uint8 fps
    const uint8_t command[6] = {
        'F', static_cast<uint8_t>(format.width >> 8), static_cast<uint8_t>(format.width),
        static_cast<uint8_t>(format.height >> 8), static_cast<uint8_t>(format.height), static_cast<uint8_t>(format.fps) };
    return send(s, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

HRESULT Engine::SetFormats(const vcam::CameraFormat& capture, const vcam::CameraFormat& output)
{
    if (!vcam::IsSupportedFormat(capture) || !vcam::IsSupportedFormat(output)) return E_INVALIDARG;

    std::lock_guard lock(m_lock);
    m_captureFormat = Pack(capture);
    m_outputFormat = Pack(output);
    // Only the process that registered the camera controls its format (not --dev / --no-camera runs).
    if (m_camera && !vcam::WriteCameraFormat(output))
    {
        OutputDebugStringW(L"VelvetEngine: couldn't write the camera format file\n");
    }
    if (m_socket != INVALID_SOCKET) SendFormatCommand(m_socket, capture);
    m_cv.notify_all(); // camera maintenance re-registers the camera when it's idle
    return S_OK;
}

bool Engine::SendBlurCommand(SOCKET s, int32_t strength)
{
    // 'B' | strength (0 = off). The high bit is explained in SendPictureCommand.
    const uint8_t command[2] = { 'B', static_cast<uint8_t>(0x80 | strength) };
    return send(s, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

void Engine::SetBackgroundBlur(int32_t strength)
{
    std::lock_guard lock(m_lock);
    m_blur = std::clamp(strength, 0, 100);
    if (m_socket != INVALID_SOCKET) SendBlurCommand(m_socket, m_blur);
}

bool Engine::SendOutlineCommand(SOCKET s, bool wanted)
{
    // 'M' | 1 = send the outline of the people with every frame. The high bit is explained in SendPictureCommand.
    const uint8_t command[2] = { 'M', static_cast<uint8_t>(0x80 | (wanted ? 1 : 0)) };
    return send(s, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

void Engine::SetBackground(std::shared_ptr<const BackgroundImage> image)
{
    std::lock_guard lock(m_lock);
    bool needed;
    {
        std::lock_guard color(m_colorLock);
        const bool was = m_background != nullptr, is = image != nullptr;
        needed = NeedsOutline();
        // From a background to blur: frames that aren't blurred yet are still on their way.
        if (was && !is && m_blur > 0)
        {
            m_leaving = m_background;
            m_leavingSince = GetTickCount64();
        }
        else if (is || m_blur == 0) m_leaving.reset(); // else keep it: the blur strength may be changing meanwhile
        m_background = std::move(image);
    }
    OutlineNeedChanged(needed);
}

void Engine::SetLight(const LightSettings& light)
{
    std::lock_guard lock(m_lock);
    bool needed;
    {
        std::lock_guard color(m_colorLock);
        needed = NeedsOutline();
        m_light = light;
    }
    OutlineNeedChanged(needed);
}

// Tells the iPhone when outlines start or stop being needed. Call with m_lock held, but not m_colorLock.
void Engine::OutlineNeedChanged(bool before)
{
    bool now;
    {
        std::lock_guard color(m_colorLock);
        now = NeedsOutline();
        if (now != before) m_outlineExpectedSince = now && m_socket != INVALID_SOCKET ? GetTickCount64() : 0;
    }
    if (now != before && m_socket != INVALID_SOCKET) SendOutlineCommand(m_socket, now);
}

bool Engine::IsOutlineMissing()
{
    std::lock_guard lock(m_colorLock);
    return m_outlineExpectedSince != 0 && GetTickCount64() - m_outlineExpectedSince > OutlineExpectedMs;
}

bool Engine::SendFocusCommand(SOCKET s, int32_t distance)
{
    // 'D' | 0 = automatic, else distance + 1. The high bit is explained in SendPictureCommand.
    const uint8_t command[2] = { 'D', static_cast<uint8_t>(0x80 | (distance < 0 ? 0 : distance + 1)) };
    return send(s, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

void Engine::SetFocus(int32_t distance)
{
    std::lock_guard lock(m_lock);
    distance = std::clamp(distance, -1, 100);
    if (distance == m_focus) return;
    m_focus = distance;
    if (m_socket != INVALID_SOCKET) SendFocusCommand(m_socket, m_focus);
}

bool Engine::FocusAt(float x, float y)
{
    // Undo what the effects did to the picture: flips first, then the crop.
    if (m_mirror != m_rotate180) x = 1 - x;
    if (m_rotate180) y = 1 - y;
    {
        std::lock_guard lock(m_colorLock);
        x = m_shownCrop.x + x * m_shownCrop.w;
        y = m_shownCrop.y + y * m_shownCrop.h;
    }
    auto percent = [](float v) { return static_cast<uint8_t>(0x80 | static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 100 + 0.5f)); };
    const uint8_t command[3] = { 'T', percent(x), percent(y) };

    std::lock_guard lock(m_lock);
    return m_socket != INVALID_SOCKET &&
           send(m_socket, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

bool Engine::SendMicCommand(SOCKET s, bool wanted)
{
    // 'A' | 1 = send the sound of the microphone. The high bit is explained in SendPictureCommand.
    const uint8_t command[2] = { 'A', static_cast<uint8_t>(0x80 | (wanted ? 1 : 0)) };
    return send(s, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

void Engine::SetMicrophone(bool enabled, bool muted)
{
    std::lock_guard mic(m_micLock);
    m_mic.Buffer().SetMuted(muted);
    if (enabled == m_micEnabled) return;
    m_micEnabled = enabled;
    // The iPhone only records while there is somewhere for the sound to go.
    auto want = [this](bool wanted) {
        std::lock_guard lock(m_lock);
        if (wanted == m_micWanted) return;
        m_micWanted = wanted;
        m_micDenied = false;
        m_lastAudioTick = 0;
        if (m_socket != INVALID_SOCKET) SendMicCommand(m_socket, wanted);
    };
    if (enabled) m_mic.Start(want);
    else
    {
        m_mic.Stop();
        want(false);
    }
}

void Engine::GetMicrophone(VELVET_MIC* mic)
{
    const ULONGLONG last = m_lastAudioTick;
    mic->state = !m_micEnabled ? VELVET_MIC_OFF
        : !m_mic.HasCable() ? VELVET_MIC_NO_CABLE
        : m_micDenied ? VELVET_MIC_NOT_ALLOWED
        : last != 0 && GetTickCount64() - last < AudioMaxAgeMs ? VELVET_MIC_ON : VELVET_MIC_WAITING;
    mic->level = m_mic.Buffer().Level();
}

bool Engine::SendPictureCommand(SOCKET s, const VELVET_PICTURE& picture)
{
    // 'Q' | quality | brightness | lock brightness | warmth (0 = auto, else value + 1) | lock focus | lens.
    // The high bit keeps older iPhone apps, which skip unknown bytes one by one, from reading a
    // value as another command.
    auto encode = [](int32_t value, int32_t maximum) {
        return static_cast<uint8_t>(0x80 | std::clamp(value, 0, maximum));
    };
    const uint8_t command[7] = {
        'Q', encode(picture.quality, 2), encode(picture.brightness, 100), encode(picture.lockBrightness != 0, 1),
        encode(picture.warmth < 0 ? 0 : std::min(picture.warmth, 100) + 1, 101), encode(picture.lockFocus != 0, 1),
        encode(picture.lens, 2) };
    return send(s, reinterpret_cast<const char*>(command), sizeof(command), 0) == sizeof(command);
}

void Engine::SetPicture(const VELVET_PICTURE& picture)
{
    std::lock_guard lock(m_lock);
    m_picture = picture;
    if (m_socket != INVALID_SOCKET) SendPictureCommand(m_socket, picture);
}

void Engine::Shutdown()
{
    SetMicrophone(false, false);
    {
        std::lock_guard lock(m_lock);
        if (!m_initialized) return;
        m_stopping = true;
        m_hasTarget = false;
        ++m_generation;
        if (m_socket != INVALID_SOCKET)
        {
            closesocket(m_socket);
            m_socket = INVALID_SOCKET;
        }
    }
    m_cv.notify_all();
    if (m_worker.joinable()) m_worker.join();
    if (m_cameraThread.joinable()) m_cameraThread.join();
    m_browser.Stop();

    if (m_camera)
    {
        RunOnMta([&] {
            m_camera->Remove();
            m_camera->Shutdown();
            m_camera.Reset();
        });
    }

    std::lock_guard lock(m_lock);
    MFShutdown();
    WSACleanup();
    m_initialized = false;
}

void Engine::Connect(const std::wstring& name, const std::wstring& address, uint16_t port)
{
    {
        std::lock_guard lock(m_lock);
        m_hasTarget = true;
        m_targetName = name;
        m_targetAddress = address;
        m_targetPort = port;
        ++m_generation;
        if (m_socket != INVALID_SOCKET)
        {
            closesocket(m_socket);
            m_socket = INVALID_SOCKET;
        }
    }
    m_cv.notify_all();
}

void Engine::Disconnect()
{
    {
        std::lock_guard lock(m_lock);
        m_hasTarget = false;
        ++m_generation;
        if (m_socket != INVALID_SOCKET)
        {
            closesocket(m_socket);
            m_socket = INVALID_SOCKET;
        }
        m_state = VELVET_STATE_IDLE;
        m_message = L"Disconnected";
    }
    m_cv.notify_all();
}

int32_t Engine::GetDevices(VELVET_DEVICE* devices, int32_t capacity)
{
    auto list = m_browser.Snapshot();
    for (int32_t i = 0; i < capacity && i < static_cast<int32_t>(list.size()); ++i)
    {
        VELVET_DEVICE device{};
        CopyString(device.name, list[i].name);
        CopyString(device.address, list[i].address);
        device.port = list[i].port;
        devices[i] = device;
    }
    return static_cast<int32_t>(list.size());
}

void Engine::GetStatus(VELVET_STATUS* status)
{
    VELVET_STATUS result{};
    {
        std::lock_guard lock(m_lock);
        result.state = m_state;
        result.width = m_width;
        result.height = m_height;
        result.fps = m_fps;
        result.bitrateKbps = m_kbps;
        result.hardwareDecode = m_hardwareActive ? 1 : 0;
        CopyString(result.deviceName, m_hasTarget ? m_targetName : std::wstring());
        CopyString(result.address, m_hasTarget ? m_targetAddress : std::wstring());
        CopyString(result.decoder, m_decoder);
        CopyString(result.message, m_message);
        result.camera = !m_camera ? VELVET_CAMERA_UNAVAILABLE : VELVET_CAMERA_READY;
        result.faces = m_faces;
        result.effectsAvailable = m_effects.IsReady() ? 1 : 0;
        result.framing = m_frameOncePending ? VELVET_FRAMING_PENDING : m_framingMode.load();
    }
    if (result.camera == VELVET_CAMERA_READY && m_writer.IsCameraInUse()) result.camera = VELVET_CAMERA_IN_USE;
    *status = result;
}

void Engine::ResetStatsLocked()
{
    m_width = m_height = m_fps = m_kbps = 0;
    m_faces = -1;
}

void Engine::WorkerLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::unique_lock lock(m_lock);
    while (!m_stopping)
    {
        if (!m_hasTarget)
        {
            m_state = VELVET_STATE_IDLE;
            m_cv.wait(lock, [this] { return m_stopping || m_hasTarget; });
            continue;
        }

        const uint64_t generation = m_generation;
        const bool usb = m_targetAddress == usbmux::Address;
        if (!usb && !m_targetName.empty())
        {
            // Follow the phone if its IP address changed (e.g. new DHCP lease).
            lock.unlock();
            auto device = m_browser.FindByName(m_targetName);
            lock.lock();
            if (generation != m_generation) continue;
            if (device)
            {
                m_targetAddress = device->address;
                m_targetPort = device->port;
            }
        }
        const std::wstring address = m_targetAddress;
        const uint16_t port = m_targetPort;
        m_state = VELVET_STATE_CONNECTING;
        m_message = usb ? L"Connecting over the cable…" : L"Connecting to " + address + L"…";

        std::wstring reason;
        lock.unlock();
        SOCKET s = usb ? usbmux::Connect(port, reason) : ConnectSocket(address, port);
        if (s != INVALID_SOCKET) TuneSocket(s);
        lock.lock();

        if (generation != m_generation || m_stopping)
        {
            if (s != INVALID_SOCKET) closesocket(s);
            continue;
        }

        if (s == INVALID_SOCKET)
        {
            if (!usb) reason = L"Can't reach " + address + L":" + std::to_wstring(port) + L". Is the app open on the iPhone?";
        }
        else
        {
            m_socket = s;
            m_state = VELVET_STATE_STREAMING;
            m_message = L"Connected";
            lock.unlock();
            reason = Stream(s);
            lock.lock();
            if (m_socket == s)
            {
                closesocket(s);
                m_socket = INVALID_SOCKET;
            }
            ResetStatsLocked();
            m_writer.ClearPreview();
            if (generation != m_generation) continue; // user disconnected or picked another phone
        }

        if (!m_autoReconnect)
        {
            m_hasTarget = false;
            m_state = VELVET_STATE_IDLE;
            m_message = reason;
            continue;
        }
        m_state = VELVET_STATE_RECONNECTING;
        m_message = reason + L" Retrying…";
        m_cv.wait_for(lock, ReconnectDelay, [&] { return m_stopping || generation != m_generation; });
    }
    lock.unlock();
    CoUninitialize();
}

std::wstring Engine::Stream(SOCKET s)
{
    H264Decoder decoder;
    HRESULT hr = decoder.Initialize(m_gpu.get(), m_hardwareDecode);
    if (FAILED(hr)) return L"Couldn't create the H.264 decoder.";
    {
        std::lock_guard lock(m_lock);
        m_hardwareActive = decoder.IsHardware();
        m_decoder = decoder.IsHardware() ? m_gpu->AdapterName() : L"CPU (software)";
    }

    std::vector<uint8_t> message;
    uint32_t frames = 0;
    uint64_t bytes = 0;
    UINT32 width = 0, height = 0;
    ULONGLONG lastReport = GetTickCount64();
    ULONGLONG lastKeyFrameRequest = 0;
    LONGLONG timestamp = 0;

    // Face detections sent by the phone (normalized frame coordinates), plus their estimated
    // velocity so masks and framing can be extrapolated between detections (~6 per second).
    std::vector<NormRect> faces;
    std::vector<NormRect> previousFaces;
    std::vector<std::pair<float, float>> faceVelocity;
    bool phoneSendsFaces = false;
    ULONGLONG lastFacesTick = 0;
    std::vector<NormRect> predicted;
    m_tracker.Reset();
    {
        std::lock_guard lock(m_colorLock);
        m_shownCrop = {};
    }
    auto lastFrameTime = std::chrono::steady_clock::now();
    double frameTime = 0; // of the moving frame
    vcam::CameraFormat appliedFormat{};

    // Tell the phone which format to capture and stream (older iPhone app versions ignore it).
    {
        // Under the lock, so a change made right now can't be overtaken by the older settings.
        std::lock_guard lock(m_lock);
        SendFormatCommand(s, CaptureFormat());
        SendPictureCommand(s, m_picture);
        SendBlurCommand(s, m_blur);
        SendFocusCommand(s, m_focus);
        std::lock_guard color(m_colorLock);
        SendOutlineCommand(s, NeedsOutline());
        m_outlineExpectedSince = NeedsOutline() ? GetTickCount64() : 0;
        m_micDenied = false;
        m_lastAudioTick = 0;
        SendMicCommand(s, m_micWanted);
    }

    // Outlines wait here for their frame, because the decoder can hold frames back.
    std::unique_ptr<Outline> nextOutline;
    std::deque<std::pair<LONGLONG, std::unique_ptr<Outline>>> outlines;
    std::vector<uint8_t> blank;

    // Without the effects there is no way to cut people out, so a background hides the whole picture.
    // Overlays are still drawn: one of them may be there to cover the camera.
    auto writeFallback = [&](const DecodedFrame& frame, bool hidden, const OverlayImage* overlay) {
        if (hidden)
        {
            const size_t pixels = size_t(frame.width) * frame.height;
            blank.assign(pixels * 3 / 2, 128);
            std::fill_n(blank.begin(), pixels, uint8_t(16));
            DecodedFrame black;
            black.y = blank.data();
            black.uv = blank.data() + pixels;
            black.pitch = static_cast<LONG>(frame.width);
            black.width = frame.width;
            black.height = frame.height;
            m_writer.Write(black, overlay);
            return;
        }
        if (frame.texture) decoder.ReadBack(frame, [&](const DecodedFrame& cpu) { m_writer.Write(cpu, overlay); });
        else m_writer.Write(frame, overlay);
    };

    auto onFrame = [&](const DecodedFrame& frame) {
        ++frames;
        if (width != frame.width || height != frame.height)
        {
            // Report the size at once, not with the next statistics, so the app shows the picture.
            std::lock_guard lock(m_lock);
            m_width = static_cast<int32_t>(frame.width);
            m_height = static_cast<int32_t>(frame.height);
        }
        width = frame.width;
        height = frame.height;

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - lastFrameTime).count();
        lastFrameTime = now;

        // Apply a changed output format on this (the only writing) thread.
        vcam::CameraFormat format = OutputFormat();
        if (!(format == appliedFormat))
        {
            m_writer.SetOutputSize(format.width, format.height);
            if (m_effects.IsReady()) m_effects.SetOutputSize(format.width, format.height);
            appliedFormat = format;
        }

        // The outline that came with this frame. Never one of another frame: that would show the room.
        std::unique_ptr<Outline> outline;
        while (!outlines.empty() && outlines.front().first <= frame.timestamp)
        {
            if (outlines.front().first == frame.timestamp) outline = std::move(outlines.front().second);
            outlines.pop_front();
        }

        std::shared_ptr<const BackgroundImage> background;
        const std::shared_ptr<const OverlayImage> overlay = m_overlay.Get();
        {
            std::lock_guard lock(m_colorLock);
            if (outline) m_outlineExpectedSince = 0;
            // An outline says whether its frame is blurred. Without outlines, all there is to go by is time.
            if (m_leaving && (outline ? outline->blurred : GetTickCount64() - m_leavingSince > LeaveBackgroundMs)) m_leaving.reset();
            background = m_background ? m_background : m_leaving;
        }

        if (!m_effects.IsReady())
        {
            writeFallback(frame, background != nullptr, overlay.get());
            return;
        }

        ULONGLONG age = GetTickCount64() - lastFacesTick;
        bool fresh = phoneSendsFaces && age < FaceDataMaxAgeMs;
        predicted.clear();
        if (fresh)
        {
            float seconds = std::min(age, 300ULL) / 1000.0f;
            for (size_t i = 0; i < faces.size(); ++i)
            {
                NormRect f = faces[i];
                f.x += faceVelocity[i].first * seconds;
                f.y += faceVelocity[i].second * seconds;
                predicted.push_back(f);
            }
        }

        // On-demand framing: frame the faces once they're visible (give up after a few seconds).
        if (m_frameOncePending)
        {
            if (fresh && m_tracker.FrameOnce(predicted, m_tightness))
            {
                m_framingMode = static_cast<int>(FramingMode::Hold);
                m_frameOncePending = false;
            }
            else if (GetTickCount64() - m_frameOnceTick > FrameOnceTimeoutMs)
            {
                m_frameOncePending = false;
            }
        }

        FrameParams params;
        params.crop = m_tracker.Update(predicted, fresh, static_cast<FramingMode>(m_framingMode.load()), m_tightness, dt);
        params.effects.mirror = m_mirror;
        params.effects.badge = m_badge;
        params.effects.background = background;
        params.effects.overlay = overlay;
        params.outline = outline.get();
        params.effects.rotate180 = m_rotate180;
        params.effects.redness = m_redness;
        params.effects.smoothing = m_smoothing;
        {
            std::lock_guard lock(m_colorLock);
            params.effects.lut = m_lut;
            params.effects.color = m_color;
            params.effects.light = m_light;
            params.effects.frame = m_frame;
            // Starts again now and then, because movements get jerky once the number is large.
            frameTime = std::fmod(frameTime + std::clamp(dt, 0.0, 0.1) * m_frameSpeed, 1800.0);
            params.effects.frame.time = static_cast<float>(frameTime);
            m_shownCrop = params.crop;
        }
        params.faces = predicted;
        params.hasFaceInfo = phoneSendsFaces;

        HRESULT result = m_effects.Process(frame, params, [&](const uint8_t* y, UINT yPitch, const uint8_t* uv, UINT uvPitch) {
            m_writer.WriteOutput(y, yPitch, uv, uvPitch);
        });
        if (FAILED(result)) writeFallback(frame, background != nullptr, overlay.get());
    };

    for (;;)
    {
        uint8_t header[5];
        if (!ReadExact(s, header, sizeof(header))) return L"Connection to the iPhone was lost.";
        uint32_t length = (uint32_t(header[0]) << 24) | (uint32_t(header[1]) << 16) | (uint32_t(header[2]) << 8) | header[3];
        if (length < 1 || length > MaxMessageSize) return L"Received invalid data from the iPhone.";
        message.resize(length - 1);
        if (!ReadExact(s, message.data(), message.size())) return L"Connection to the iPhone was lost.";
        bytes += length + 4;

        if (header[4] == MessageVideo && !message.empty())
        {
            if (nextOutline)
            {
                outlines.emplace_back(timestamp, std::move(nextOutline));
                if (outlines.size() > 64) outlines.pop_front();
            }
            hr = decoder.Decode(message.data(), message.size(), timestamp, onFrame);
            timestamp += 333'333;
            if (FAILED(hr) && GetTickCount64() - lastKeyFrameRequest > 1000)
            {
                lastKeyFrameRequest = GetTickCount64();
                send(s, reinterpret_cast<const char*>(&RequestKeyFrame), 1, 0);
            }
        }
        else if (header[4] == MessageOutline)
        {
            // A damaged one stays empty: then the background covers this frame.
            nextOutline = std::make_unique<Outline>();
            ReadOutline(message.data(), message.size(), *nextOutline);
        }
        else if (header[4] == MessageAudio)
        {
            m_micDenied = message.empty();
            if (!message.empty())
            {
                m_lastAudioTick = GetTickCount64();
                if (m_mic.HasCable()) m_mic.Buffer().Push(message.data(), message.size());
            }
        }
        else if (header[4] == MessageFaces && !message.empty())
        {
            // u8 count, then count x (x, y, w, h) as little-endian float32, normalized, top-left origin.
            size_t count = std::min<size_t>(message[0], MaxFacesPerMessage);
            if (message.size() >= 1 + count * 16)
            {
                faces.clear();
                for (size_t i = 0; i < count; ++i)
                {
                    float v[4];
                    memcpy(v, message.data() + 1 + i * 16, sizeof(v));
                    // Vision boxes can extend past the frame edge: clamp the edges, not origin and size,
                    // so faces at the border don't get shifted.
                    float x0 = std::clamp(v[0], 0.0f, 1.0f), y0 = std::clamp(v[1], 0.0f, 1.0f);
                    float x1 = std::clamp(v[0] + v[2], 0.0f, 1.0f), y1 = std::clamp(v[1] + v[3], 0.0f, 1.0f);
                    if (!std::isfinite(v[0] + v[1] + v[2] + v[3])) continue;
                    NormRect r{ x0, y0, x1 - x0, y1 - y0 };
                    if (r.w > 0.005f && r.h > 0.005f) faces.push_back(r);
                }
                // Largest faces first, so the effects pipeline keeps the most important ones.
                std::sort(faces.begin(), faces.end(), [](const NormRect& a, const NormRect& b) { return a.w * a.h > b.w * b.h; });

                // Velocity per face from the nearest face in the previous detection.
                ULONGLONG tick = GetTickCount64();
                float interval = (tick - lastFacesTick) / 1000.0f;
                faceVelocity.assign(faces.size(), { 0.0f, 0.0f });
                if (phoneSendsFaces && interval > 0.02f && interval < 0.6f)
                {
                    for (size_t i = 0; i < faces.size(); ++i)
                    {
                        float best = faces[i].w; // only match faces that moved less than their width
                        for (const NormRect& p : previousFaces)
                        {
                            float dx = faces[i].cx() - p.cx(), dy = faces[i].cy() - p.cy();
                            float distance = std::sqrt(dx * dx + dy * dy);
                            if (distance < best)
                            {
                                best = distance;
                                faceVelocity[i] = { (faces[i].x - p.x) / interval, (faces[i].y - p.y) / interval };
                            }
                        }
                    }
                }
                previousFaces = faces;
                phoneSendsFaces = true;
                lastFacesTick = tick;
            }
        }

        ULONGLONG now = GetTickCount64();
        if (now - lastReport >= 1000)
        {
            std::lock_guard lock(m_lock);
            double seconds = (now - lastReport) / 1000.0;
            m_fps = static_cast<int32_t>(frames / seconds + 0.5);
            m_kbps = static_cast<int32_t>(bytes * 8 / 1000 / seconds);
            m_width = static_cast<int32_t>(width);
            m_height = static_cast<int32_t>(height);
            m_faces = !phoneSendsFaces ? -1 : (now - lastFacesTick < FaceDataMaxAgeMs ? static_cast<int32_t>(faces.size()) : 0);
            m_message = L"Streaming";
            frames = 0;
            bytes = 0;
            lastReport = now;
        }
    }
}

// ---------------------------------------------------------------------------
// C API
// ---------------------------------------------------------------------------

namespace
{
    // Intentionally never destroyed: DNS-SD callbacks may still arrive while the process exits.
    Engine& TheEngine()
    {
        static Engine* engine = new Engine();
        return *engine;
    }
}

VELVET_API HRESULT __stdcall VELVET_Initialize() { return TheEngine().Initialize(); }
VELVET_API HRESULT __stdcall VELVET_StartVirtualCamera() { return TheEngine().StartVirtualCamera(); }
VELVET_API void __stdcall VELVET_Shutdown() { TheEngine().Shutdown(); }

VELVET_API void __stdcall VELVET_Connect(const wchar_t* name, const wchar_t* address, uint16_t port)
{
    TheEngine().Connect(name ? name : L"", address ? address : L"", port);
}

VELVET_API void __stdcall VELVET_Disconnect() { TheEngine().Disconnect(); }
VELVET_API void __stdcall VELVET_SetAutoReconnect(BOOL enabled) { TheEngine().SetAutoReconnect(enabled != FALSE); }
VELVET_API void __stdcall VELVET_SetHardwareDecode(BOOL enabled) { TheEngine().SetHardwareDecode(enabled != FALSE); }
VELVET_API void __stdcall VELVET_SetTransform(BOOL mirror, BOOL rotate180) { TheEngine().SetTransform(mirror != FALSE, rotate180 != FALSE); }
VELVET_API void __stdcall VELVET_SetPreviewEnabled(BOOL enabled) { TheEngine().SetPreviewEnabled(enabled != FALSE); }
VELVET_API void __stdcall VELVET_SetAutoFraming(BOOL enabled, float tightness) { TheEngine().SetAutoFraming(enabled != FALSE, tightness); }
VELVET_API void __stdcall VELVET_FrameOnce() { TheEngine().FrameOnce(); }
VELVET_API void __stdcall VELVET_ResetFraming() { TheEngine().ResetFraming(); }
VELVET_API HRESULT __stdcall VELVET_SetOutputFormat(int32_t width, int32_t height, int32_t fps)
{
    return VELVET_SetFormats(width, height, width, height, fps);
}
VELVET_API HRESULT __stdcall VELVET_SetFormats(int32_t captureWidth, int32_t captureHeight, int32_t width, int32_t height, int32_t fps)
{
    if (captureWidth <= 0 || captureHeight <= 0 || width <= 0 || height <= 0 || fps <= 0) return E_INVALIDARG;
    return TheEngine().SetFormats(
        { static_cast<uint32_t>(captureWidth), static_cast<uint32_t>(captureHeight), static_cast<uint32_t>(fps) },
        { static_cast<uint32_t>(width), static_cast<uint32_t>(height), static_cast<uint32_t>(fps) });
}
VELVET_API void __stdcall VELVET_SetBackgroundBlur(int32_t strength) { TheEngine().SetBackgroundBlur(strength); }
VELVET_API const wchar_t* __stdcall VELVET_GetBackgroundName(int32_t id) { return background::SceneName(id); }
VELVET_API BOOL __stdcall VELVET_SetBackground(int32_t id)
{
    auto image = background::Scene(id);
    if (!image && id != 0) return FALSE; // keep hiding the room
    TheEngine().SetBackground(image);
    return TRUE;
}
static BOOL LoadBackground(const wchar_t* path, wchar_t* error, int32_t errorCapacity, bool use)
{
    std::wstring message;
    std::shared_ptr<const BackgroundImage> image;
    if (path) RunOnMta([&] { image = background::Load(path, message); });
    if (image && use) TheEngine().SetBackground(image);
    if (error && errorCapacity > 0) wcsncpy_s(error, errorCapacity, message.c_str(), _TRUNCATE);
    return image != nullptr;
}
VELVET_API BOOL __stdcall VELVET_SetBackgroundFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity)
{
    return LoadBackground(path, error, errorCapacity, true);
}
VELVET_API BOOL __stdcall VELVET_CheckBackgroundFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity)
{
    return LoadBackground(path, error, errorCapacity, false);
}
VELVET_API void __stdcall VELVET_SetLight(int32_t direction, float strength, float warmth)
{
    TheEngine().SetLight({ std::clamp(direction, 0, 3), std::clamp(strength, 0.0f, 1.0f), std::clamp(warmth, -1.0f, 1.0f) });
}
VELVET_API BOOL __stdcall VELVET_IsOutlineMissing() { return TheEngine().IsOutlineMissing(); }
VELVET_API void __stdcall VELVET_SetFocus(int32_t distance) { TheEngine().SetFocus(distance); }
VELVET_API BOOL __stdcall VELVET_FocusAt(float x, float y) { return TheEngine().FocusAt(x, y) ? TRUE : FALSE; }
VELVET_API const wchar_t* __stdcall VELVET_GetFilterName(int32_t id) { return colorlut::FilterName(id); }
VELVET_API BOOL __stdcall VELVET_SetFilter(int32_t id)
{
    auto lut = colorlut::BuiltIn(id);
    TheEngine().SetLut(lut);
    return lut || id == 0;
}
VELVET_API BOOL __stdcall VELVET_SetFilterFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity)
{
    std::wstring message;
    auto lut = path ? colorlut::Load(path, message) : nullptr;
    if (lut) TheEngine().SetLut(lut);
    if (error && errorCapacity > 0) wcsncpy_s(error, errorCapacity, message.c_str(), _TRUNCATE);
    return lut != nullptr;
}
VELVET_API BOOL __stdcall VELVET_CheckFilterFile(const wchar_t* path, wchar_t* error, int32_t errorCapacity)
{
    std::wstring message;
    auto lut = path ? colorlut::Load(path, message) : nullptr;
    if (error && errorCapacity > 0) wcsncpy_s(error, errorCapacity, message.c_str(), _TRUNCATE);
    return lut != nullptr;
}
VELVET_API void __stdcall VELVET_SetMicrophone(BOOL enabled, BOOL muted) { TheEngine().SetMicrophone(enabled != FALSE, muted != FALSE); }
VELVET_API void __stdcall VELVET_GetMicrophone(VELVET_MIC* mic)
{
    if (mic) TheEngine().GetMicrophone(mic);
}
VELVET_API void __stdcall VELVET_SetBadge(BOOL show) { TheEngine().SetBadge(show != FALSE); }
VELVET_API BOOL __stdcall VELVET_SetOverlay(const uint8_t* bgra, int32_t width, int32_t height, int32_t stride)
{
    return TheEngine().SetOverlay(bgra, width, height, stride) ? TRUE : FALSE;
}
VELVET_API void __stdcall VELVET_SetAnimatedFrame(int32_t style, float strength, float speed, float size, uint32_t rgb, BOOL nameBar)
{
    const auto within = [](float value, float low, float high) { return std::isfinite(value) ? std::clamp(value, low, high) : 1.0f; };
    AnimatedFrame frame;
    frame.style = style > 0 && style < AnimatedFrame::Count ? style : AnimatedFrame::Off;
    frame.strength = within(strength, 0.2f, 1.5f);
    frame.size = within(size, 0.5f, 1.5f);
    for (int i = 0; i < 3; ++i) frame.color[i] = ((rgb >> (16 - 8 * i)) & 0xFF) / 255.0f;
    frame.nameBar = nameBar != FALSE;
    TheEngine().SetAnimatedFrame(frame, within(speed, 0.1f, 3.0f));
}

VELVET_API void __stdcall VELVET_SetColor(float strength, float contrast, float saturation, float vignette)
{
    TheEngine().SetColor({ strength, contrast, saturation, vignette });
}
VELVET_API void __stdcall VELVET_SetRetouch(float redness, float smoothing) { TheEngine().SetRetouch(redness, smoothing); }

VELVET_API void __stdcall VELVET_SetPicture(const VELVET_PICTURE* picture)
{
    if (picture) TheEngine().SetPicture(*picture);
}

VELVET_API int32_t __stdcall VELVET_GetDevices(VELVET_DEVICE* devices, int32_t capacity)
{
    return TheEngine().GetDevices(devices, devices ? capacity : 0);
}

VELVET_API void __stdcall VELVET_RefreshDevices() { TheEngine().RefreshDevices(); }

VELVET_API void __stdcall VELVET_GetStatus(VELVET_STATUS* status)
{
    if (status) TheEngine().GetStatus(status);
}

VELVET_API int64_t __stdcall VELVET_GetPreviewFrame(uint8_t* bgra, int32_t stride, int64_t lastFrameId)
{
    return TheEngine().GetPreview(bgra, stride, lastFrameId);
}
