#include "WebcamList.h"

#include <ks.h>
#include <ksmedia.h>
#include <mfapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr auto ListInterval = std::chrono::seconds(2);
    // KSCATEGORY_SENSOR_CAMERA: infrared and depth cameras
    constexpr GUID SensorCameras = { 0x24e552d7, 0x6523, 0x47f7, { 0xa6, 0x47, 0xd3, 0x46, 0x5b, 0xf1, 0xf5, 0xca } };

    std::wstring Text(IMFActivate* device, const GUID& key)
    {
        wchar_t* text = nullptr;
        UINT32 length = 0;
        if (FAILED(device->GetAllocatedString(key, &text, &length))) return {};
        std::wstring result(text, length);
        CoTaskMemFree(text);
        return result;
    }

    std::vector<Webcam> Devices(const GUID* category)
    {
        std::vector<Webcam> result;
        ComPtr<IMFAttributes> attributes;
        if (FAILED(MFCreateAttributes(&attributes, 2))) return result;
        attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        if (category) attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_CATEGORY, *category);
        IMFActivate** devices = nullptr;
        UINT32 count = 0;
        if (FAILED(MFEnumDeviceSources(attributes.Get(), &devices, &count))) return result;
        for (UINT32 i = 0; i < count; ++i)
        {
            Webcam webcam{ Text(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME), Text(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK) };
            if (!webcam.id.empty()) result.push_back(std::move(webcam));
            devices[i]->Release();
        }
        CoTaskMemFree(devices);
        return result;
    }
}

std::vector<Webcam> ListWebcams()
{
    std::vector<Webcam> webcams = Devices(nullptr);
    const std::vector<Webcam> sensors = Devices(&SensorCameras);
    std::erase_if(webcams, [&](const Webcam& w) {
        return IsOwnCamera(w) || std::any_of(sensors.begin(), sensors.end(), [&](const Webcam& s) { return IsSameDevice(w.id, s.id); });
    });
    return webcams;
}

HRESULT OpenWebcam(const std::wstring& id, IMFMediaSource** source)
{
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 2);
    if (FAILED(hr)) return hr;
    attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    attributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, id.c_str());
    return MFCreateDeviceSource(attributes.Get(), source);
}

void WebcamList::Start(std::function<std::vector<Webcam>()> list)
{
    Stop();
    m_running = true;
    m_thread = std::thread([this, list = std::move(list)] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::unique_lock lock(m_lock);
        while (m_running)
        {
            lock.unlock();
            auto webcams = list();
            lock.lock();
            m_webcams = std::move(webcams);
            m_changed.wait_for(lock, ListInterval, [this] { return !m_running; });
        }
        lock.unlock();
        CoUninitialize();
    });
}

void WebcamList::Stop()
{
    {
        std::lock_guard lock(m_lock);
        m_running = false;
    }
    m_changed.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

std::vector<Webcam> WebcamList::Snapshot()
{
    std::lock_guard lock(m_lock);
    return m_webcams;
}
