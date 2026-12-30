#include "MicOutput.h"

#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <wrl/client.h>

#include <string>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr DWORD LookAgainMs = 2000;
    constexpr REFERENCE_TIME BufferDuration = 200'000; // 20 ms

    std::wstring ReadName(IPropertyStore* store, const PROPERTYKEY& key)
    {
        PROPVARIANT value;
        PropVariantInit(&value);
        std::wstring text;
        if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal) text = value.pwszVal;
        PropVariantClear(&value);
        return text;
    }

    // Only ever VB-CABLE: the iPhone's sound on the speakers would echo. Newer versions also have an
    // output with 16 channels, so the plain "CABLE Input" comes first.
    ComPtr<IMMDevice> FindCable()
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDeviceCollection> devices;
        UINT count = 0;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
            FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)) || FAILED(devices->GetCount(&count)))
        {
            return nullptr;
        }
        ComPtr<IMMDevice> found;
        for (UINT i = 0; i < count; ++i)
        {
            ComPtr<IMMDevice> device;
            ComPtr<IPropertyStore> store;
            if (FAILED(devices->Item(i, &device)) || FAILED(device->OpenPropertyStore(STGM_READ, &store))) continue;
            if (ReadName(store.Get(), PKEY_DeviceInterface_FriendlyName).find(L"VB-Audio Virtual Cable") == std::wstring::npos) continue;
            if (ReadName(store.Get(), PKEY_Device_FriendlyName).starts_with(L"CABLE Input")) return device;
            if (!found) found = device;
        }
        return found;
    }
}

void MicOutput::Start(std::function<void(bool)> onCable)
{
    if (m_thread.joinable()) return;
    m_onCable = std::move(onCable);
    m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (m_stop) m_thread = std::thread([this] { Run(); });
}

void MicOutput::Stop()
{
    if (!m_thread.joinable()) return;
    SetEvent(m_stop);
    m_thread.join();
    CloseHandle(m_stop);
    m_stop = nullptr;
    m_cable = false;
    m_buffer.Clear();
}

void MicOutput::SetCable(bool present)
{
    if (m_cable.exchange(present) != present) m_onCable(present);
}

void MicOutput::Run()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    do
    {
        Play();
        SetCable(false);
        m_buffer.Clear();
    } while (WaitForSingleObject(m_stop, LookAgainMs) == WAIT_TIMEOUT);
    CoUninitialize();
}

bool MicOutput::Play()
{
    ComPtr<IMMDevice> device = FindCable();
    if (!device) return false;

    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = AudioBuffer::SampleRate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = 2;
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    // Windows converts to whatever the cable is set to.
    constexpr DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    UINT32 size = 0;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()))) ||
        FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, BufferDuration, 0, &format, nullptr)) ||
        FAILED(client->GetBufferSize(&size)) || FAILED(client->GetService(IID_PPV_ARGS(&render))))
    {
        return false;
    }
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ready) return false;
    if (SUCCEEDED(client->SetEventHandle(ready)) && SUCCEEDED(client->Start()))
    {
        DWORD task = 0;
        HANDLE priority = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        SetCable(true);
        const HANDLE events[] = { m_stop, ready };
        for (;;)
        {
            const DWORD result = WaitForMultipleObjects(2, events, FALSE, LookAgainMs);
            if (result == WAIT_OBJECT_0) break;
            UINT32 queued = 0;
            BYTE* data = nullptr;
            if (FAILED(client->GetCurrentPadding(&queued))) break; // the cable was removed or changed
            const UINT32 frames = size - queued;
            if (frames == 0) continue;
            if (FAILED(render->GetBuffer(frames, &data))) break;
            m_buffer.Pull(reinterpret_cast<int16_t*>(data), frames);
            if (FAILED(render->ReleaseBuffer(frames, 0))) break;
        }
        client->Stop();
        if (priority) AvRevertMmThreadCharacteristics(priority);
    }
    CloseHandle(ready);
    return true;
}
