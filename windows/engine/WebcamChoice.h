#pragma once

// Which webcam and which of its formats to use, and what to tell the user. Only rules, so they can be tested
// without a camera.

#include "../common/SharedFrame.h"

#include <windows.h>
#include <mferror.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

struct WebcamFormat
{
    uint32_t width = 0, height = 0;
    double fps = 0;
    bool compressed = false; // MJPEG or H.264
    uint32_t index = 0;      // the camera's number for it
};

struct Webcam
{
    std::wstring name;
    std::wstring id; // Windows' name for the device and the port it's in
    bool operator==(const Webcam&) const = default;
};

// capture: what would be ideal. Fluent first, then widescreen, size, speed and uncompressed. Returns the position
// in formats, or nothing if there's no usable one.
inline std::optional<size_t> ChooseWebcamFormat(const std::vector<WebcamFormat>& formats, const vcam::CameraFormat& capture)
{
    constexpr double SameSpeed = 0.5; // 29.97 is as good as 30
    std::optional<size_t> best;
    using Score = std::tuple<bool, bool, bool, double, bool, double, bool>; // larger is better
    Score bestScore{};
    for (size_t i = 0; i < formats.size(); ++i)
    {
        const WebcamFormat& f = formats[i];
        if (f.width < 2 || f.height < 2 || !(f.fps > 0)) continue;
        const bool wide = std::abs(double(f.width) / f.height - 16.0 / 9) < 0.02 && f.width >= 1280 && f.height >= 720;
        const bool large = f.width >= capture.width && f.height >= capture.height;
        const double pixels = double(f.width) * f.height;
        const bool fast = f.fps > capture.fps - SameSpeed;
        const double speed = std::round(f.fps);
        const Score score{ f.fps > 24 - SameSpeed, wide, large, large ? -pixels : pixels, fast, fast ? -speed : speed, !f.compressed };
        if (best && score <= bestScore) continue;
        best = i;
        bestScore = score;
    }
    return best;
}

// Finds a webcam that was used before. In another port it has another ID; then its name has to do, but only if
// there's no doubt. hasTwin: another one with this name was seen beside it, so the one that's left may be that.
inline std::optional<Webcam> FindWebcam(const std::vector<Webcam>& present, const Webcam& wanted, bool hasTwin = false)
{
    for (const Webcam& w : present)
        if (_wcsicmp(w.id.c_str(), wanted.id.c_str()) == 0) return w;
    if (hasTwin) return std::nullopt;
    std::optional<Webcam> found;
    for (const Webcam& w : present)
    {
        if (wanted.name.empty() || w.name != wanted.name) continue;
        if (found) return std::nullopt;
        found = w;
    }
    return found;
}

// Whether this webcam and another one with the same name are both there.
inline bool HasTwin(const std::vector<Webcam>& present, const Webcam& webcam)
{
    bool there = false, twin = false;
    for (const Webcam& w : present)
    {
        if (_wcsicmp(w.id.c_str(), webcam.id.c_str()) == 0) there = true;
        else if (w.name == webcam.name) twin = true;
    }
    return there && twin;
}

// Velvet's own camera: it would show its own picture.
inline bool IsOwnCamera(const Webcam& w)
{
    return _wcsnicmp(w.id.c_str(), L"\\\\?\\swd#", 8) == 0 && wcsncmp(w.name.c_str(), vcam::FriendlyName, wcslen(vcam::FriendlyName)) == 0;
}

// A camera has one ID per group it's in: \\?\<device>#{<group>}\<camera>. Only the group may differ; one
// device can have a normal and an infrared camera.
inline bool IsSameDevice(const std::wstring& a, const std::wstring& b)
{
    const size_t group = a.rfind(L"#{");
    if (group == std::wstring::npos || group != b.rfind(L"#{") || _wcsnicmp(a.c_str(), b.c_str(), group) != 0) return false;
    const size_t endA = a.find(L'}', group), endB = b.find(L'}', group);
    return endA != std::wstring::npos && endB != std::wstring::npos && _wcsicmp(a.c_str() + endA, b.c_str() + endB) == 0;
}

inline std::wstring WebcamMessage(HRESULT error, const std::wstring& name)
{
    switch (error)
    {
    case MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED:
    case HRESULT_FROM_WIN32(ERROR_NOT_FOUND):
        return name + L" isn't plugged in.";
    case MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED:
    case MF_E_HW_MFT_FAILED_START_STREAMING:
        return name + L" is being used by another app. Close that app, or turn its camera off.";
    case E_ACCESSDENIED:
        return L"Windows doesn't let apps use the camera. Turn it on in Settings, Privacy & security, Camera.";
    case HRESULT_FROM_WIN32(ERROR_TIMEOUT):
        return name + L" stopped sending a picture.";
    case MF_E_INVALIDMEDIATYPE:
        return L"Velvet can't use the picture from " + name + L".";
    }
    wchar_t code[16];
    swprintf_s(code, L"0x%08X", static_cast<unsigned>(error));
    return L"Couldn't open " + name + L" (" + code + L").";
}
