// VelvetEngine: connection management, decoding, virtual camera and preview behind a C API.

#include "Engine.h"

#include <ws2tcpip.h>
#include <avrt.h>
#include <mfapi.h>
#include <mferror.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <vector>

#include "FaceFinder.h"
#include "H264Decoder.h"
#include "PictureFeed.h"
#include "SlowWatch.h"
#include "UsbMux.h"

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
    constexpr uint8_t MaxFacesPerMessage = 8;
    constexpr ULONGLONG OutlineExpectedMs = 3000;
    constexpr ULONGLONG AudioMaxAgeMs = 1000;
    constexpr wchar_t WebcamAddress[] = L"webcam";
    constexpr DWORD WebcamTimeoutMs = 5000;
    constexpr double SlowPictureMs = 40; // work per picture that leaves no room for a fluent one

    std::wstring OwnFolder()
    {
        HMODULE module = nullptr;
        wchar_t path[MAX_PATH]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&OwnFolder), &module);
        const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
        const std::wstring file(path, length);
        return file.substr(0, file.find_last_of(L'\\'));
    }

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
    if (m_options.effects && SUCCEEDED(gpu->Create()))
    {
        m_gpu = std::move(gpu);
        vcam::CameraFormat format = OutputFormat();
        if (FAILED(m_effects.Initialize(m_gpu.get(), format.width, format.height)))
        {
            OutputDebugStringW(L"VelvetEngine: effects pipeline unavailable\n");
        }
    }

    m_browser.Start();
    m_webcams.Start(m_options.webcams.list);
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
    {
        std::lock_guard color(m_colorLock);
        m_blur = std::clamp(strength, 0, 100);
    }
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
    if (m_peopleFailed && NeedsPeople()) return true;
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
        CloseConnectionLocked();
    }
    m_cv.notify_all();
    if (m_worker.joinable()) m_worker.join();
    if (m_cameraThread.joinable()) m_cameraThread.join();
    m_browser.Stop();
    m_webcams.Stop();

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

// Ends what the worker thread is waiting for. Call with m_lock held.
void Engine::CloseConnectionLocked()
{
    if (m_socket != INVALID_SOCKET)
    {
        closesocket(m_socket);
        m_socket = INVALID_SOCKET;
    }
    if (m_webcam) m_webcam->Cancel();
    m_connectedWebcam.reset();
}

void Engine::Connect(const std::wstring& name, const std::wstring& address, uint16_t port)
{
    {
        std::lock_guard lock(m_lock);
        m_hasTarget = true;
        m_targetIsWebcam = false;
        m_targetName = name;
        m_targetAddress = address;
        m_targetPort = port;
        ++m_generation;
        CloseConnectionLocked();
    }
    m_cv.notify_all();
}

void Engine::ConnectWebcam(const Webcam& webcam, bool hasTwin)
{
    {
        std::lock_guard lock(m_lock);
        m_hasTarget = true;
        m_targetIsWebcam = true;
        m_targetName = webcam.name;
        m_targetAddress = WebcamAddress;
        m_targetWebcamId = webcam.id;
        m_targetHasTwin = hasTwin;
        ++m_generation;
        CloseConnectionLocked();
    }
    m_cv.notify_all();
}

std::optional<Webcam> Engine::ConnectedWebcam()
{
    std::lock_guard lock(m_lock);
    return m_connectedWebcam;
}

void Engine::Disconnect()
{
    {
        std::lock_guard lock(m_lock);
        m_hasTarget = false;
        ++m_generation;
        CloseConnectionLocked();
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
        result.source = m_hasTarget && m_targetIsWebcam ? 1 : 0;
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
        std::wstring reason;
        if (m_targetIsWebcam)
        {
            const Webcam wanted{ m_targetName, m_targetWebcamId };
            auto reader = std::make_shared<WebcamReader>(m_options.webcams);
            m_webcam = reader;
            m_state = VELVET_STATE_CONNECTING;
            m_message = L"Opening " + wanted.name + L"…";
            lock.unlock();
            reason = StreamWebcam(*reader, wanted, generation);
            reader->Close();
            lock.lock();
            m_webcam.reset();
            m_connectedWebcam.reset();
            ResetStatsLocked();
            m_writer.ClearPreview();
            if (generation != m_generation || m_stopping) continue;
            EndConnectionLocked(lock, reason, generation);
            continue;
        }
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

        EndConnectionLocked(lock, reason, generation);
    }
    lock.unlock();
    CoUninitialize();
}

// After a connection was lost or failed: gives up, or waits before the next attempt.
void Engine::EndConnectionLocked(std::unique_lock<std::mutex>& lock, const std::wstring& reason, uint64_t generation)
{
    if (!m_autoReconnect)
    {
        m_hasTarget = false;
        m_state = VELVET_STATE_IDLE;
        m_message = reason;
        return;
    }
    m_state = VELVET_STATE_RECONNECTING;
    m_message = reason + L" Retrying…";
    m_cv.wait_for(lock, ReconnectDelay, [&] { return m_stopping || generation != m_generation; });
}

// Shows a webcam's pictures until it fails or the user wants something else. Returns what to tell the user.
std::wstring Engine::StreamWebcam(WebcamReader& reader, const Webcam& wanted, uint64_t generation)
{
    const auto present = m_options.webcams.list();
    bool hasTwin;
    {
        std::lock_guard lock(m_lock);
        hasTwin = m_targetHasTwin;
    }
    const auto webcam = FindWebcam(present, wanted, hasTwin);
    if (!webcam) return WebcamMessage(HRESULT_FROM_WIN32(ERROR_NOT_FOUND), wanted.name);
    auto lookForTwin = [&](const std::vector<Webcam>& list) {
        if (!HasTwin(list, *webcam)) return;
        std::lock_guard lock(m_lock);
        if (generation == m_generation) m_targetHasTwin = true;
    };
    lookForTwin(present);

    GpuDevice* gpu = m_hardwareDecode && m_effects.IsReady() ? m_gpu.get() : nullptr;
    vcam::CameraFormat format = CaptureFormat();
    HRESULT hr = reader.Open(webcam->id, format, gpu);
    if (FAILED(hr)) return WebcamMessage(hr, webcam->name);

    // Without this, single pictures take many times longer while the PC is busy.
    DWORD task = 0;
    HANDLE priority = AvSetMmThreadCharacteristicsW(L"Capture", &task);
    {
        std::lock_guard color(m_colorLock);
        m_outlineExpectedSince = 0;
    }
    PictureFeed feed(*this, [&](const DecodedFrame& frame, const H264Decoder::FrameCallback& use) { reader.ReadBack(frame, use); }, true);
    FaceFinder faces;
    if (m_effects.IsReady()) faces.Start(); // without it the status says that nothing is known about faces
    m_people.Reset();
    std::vector<uint8_t> shrunk;
    SlowWatch slow;
    uint32_t pictures = 0;
    double work = 0; // milliseconds in the last second
    auto lastCheck = std::chrono::steady_clock::now();
    bool first = true;
    while (SUCCEEDED(hr))
    {
        if (const vcam::CameraFormat now = CaptureFormat(); !(now == format))
        {
            format = now;
            if (reader.WouldChange(format))
            {
                hr = reader.Open(webcam->id, format, gpu);
                if (FAILED(hr)) break;
            }
        }
        hr = reader.Next(WebcamTimeoutMs, [&](const DecodedFrame& frame) {
            if (first)
            {
                std::lock_guard lock(m_lock);
                if (generation != m_generation) return;
                m_hardwareActive = false;
                m_decoder = L"Webcam";
                m_connectedWebcam = webcam;
                m_state = VELVET_STATE_STREAMING;
                m_message = L"Connected";
                first = false;
            }
            const auto begin = std::chrono::steady_clock::now();
            bool needed;
            {
                std::lock_guard color(m_colorLock);
                needed = m_effects.IsReady() && NeedsPeople();
            }
            // Only ever the people in this very picture. Without them, all of it is hidden.
            std::unique_ptr<Outline> outline;
            if (needed && m_peopleReady)
            {
                outline = std::make_unique<Outline>();
                if (FAILED(m_effects.ReadSmall(frame, PersonFinder::Width, PersonFinder::Height, shrunk)) || !m_people.Find(shrunk, *outline)) outline.reset();
            }
            else if (!needed) m_people.Reset();

            if (auto found = faces.Take()) feed.SetFaces(std::move(*found));
            if (faces.Wants() && SUCCEEDED(m_effects.ReadSmall(frame, FaceFinder::Width, FaceFinder::Height, shrunk))) faces.Submit(std::move(shrunk));
            feed.Show(frame, std::move(outline));
            work += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            ++pictures;

            // After this picture, because it takes a moment.
            if (needed && !m_peopleReady && !m_peopleFailed)
            {
                std::wstring error;
                m_peopleReady = m_people.Start(m_options.modelFolder.empty() ? OwnFolder() : m_options.modelFolder, error);
                m_peopleFailed = !m_peopleReady;
                if (m_peopleFailed) OutputDebugStringW((L"VelvetEngine: " + error + L"\n").c_str());
            }
        });
        feed.Report(0);
        const auto now = std::chrono::steady_clock::now();
        if (const double seconds = std::chrono::duration<double>(now - lastCheck).count(); seconds >= 1)
        {
            bool hiding;
            {
                std::lock_guard color(m_colorLock);
                hiding = m_background || m_blur > 0;
            }
            m_effectTooSlow = slow.Update(seconds, pictures / seconds, hiding && pictures > 0 && work / pictures > SlowPictureMs);
            lookForTwin(m_webcams.Snapshot());
            pictures = 0;
            work = 0;
            lastCheck = now;
        }
    }
    m_effectTooSlow = false;
    m_peopleFailed = false; // the next time it may work
    if (priority) AvRevertMmThreadCharacteristics(priority);
    return WebcamMessage(hr, webcam->name);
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
    ULONGLONG lastKeyFrameRequest = 0;
    LONGLONG timestamp = 0;
    PictureFeed feed(*this, [&](const DecodedFrame& frame, const H264Decoder::FrameCallback& use) { decoder.ReadBack(frame, use); }, false);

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
    auto show = [&](const DecodedFrame& frame) {
        // The outline that came with this frame. Never one of another frame: that would show the room.
        std::unique_ptr<Outline> outline;
        while (!outlines.empty() && outlines.front().first <= frame.timestamp)
        {
            if (outlines.front().first == frame.timestamp) outline = std::move(outlines.front().second);
            outlines.pop_front();
        }
        feed.Show(frame, std::move(outline));
    };

    for (;;)
    {
        uint8_t header[5];
        if (!ReadExact(s, header, sizeof(header))) return L"Connection to the iPhone was lost.";
        uint32_t length = (uint32_t(header[0]) << 24) | (uint32_t(header[1]) << 16) | (uint32_t(header[2]) << 8) | header[3];
        if (length < 1 || length > MaxMessageSize) return L"Received invalid data from the iPhone.";
        message.resize(length - 1);
        if (!ReadExact(s, message.data(), message.size())) return L"Connection to the iPhone was lost.";

        if (header[4] == MessageVideo && !message.empty())
        {
            if (nextOutline)
            {
                outlines.emplace_back(timestamp, std::move(nextOutline));
                if (outlines.size() > 64) outlines.pop_front();
            }
            hr = decoder.Decode(message.data(), message.size(), timestamp, show);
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
                std::vector<NormRect> faces;
                for (size_t i = 0; i < count; ++i)
                {
                    float v[4];
                    memcpy(v, message.data() + 1 + i * 16, sizeof(v));
                    if (std::isfinite(v[0] + v[1] + v[2] + v[3])) faces.push_back({ v[0], v[1], v[2], v[3] });
                }
                feed.SetFaces(std::move(faces));
            }
        }

        feed.Report(uint64_t(length) + 4);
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

VELVET_API void __stdcall VELVET_ConnectWebcam(const wchar_t* name, const wchar_t* id, BOOL hasTwin)
{
    TheEngine().ConnectWebcam({ name ? name : L"", id ? id : L"" }, hasTwin != FALSE);
}
VELVET_API BOOL __stdcall VELVET_GetConnectedWebcam(VELVET_WEBCAM* webcam)
{
    const auto connected = TheEngine().ConnectedWebcam();
    if (!webcam || !connected) return FALSE;
    *webcam = {};
    CopyString(webcam->name, connected->name);
    CopyString(webcam->id, connected->id);
    return TRUE;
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
VELVET_API BOOL __stdcall VELVET_IsEffectTooSlow() { return TheEngine().IsEffectTooSlow(); }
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

VELVET_API int32_t __stdcall VELVET_GetWebcams(VELVET_WEBCAM* webcams, int32_t capacity)
{
    const auto list = TheEngine().Webcams();
    for (int32_t i = 0; webcams && i < capacity && i < static_cast<int32_t>(list.size()); ++i)
    {
        webcams[i] = {};
        CopyString(webcams[i].name, list[i].name);
        CopyString(webcams[i].id, list[i].id);
    }
    return static_cast<int32_t>(list.size());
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
