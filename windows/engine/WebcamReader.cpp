#include "WebcamReader.h"

#include "GpuDevice.h"

#include <mfapi.h>
#include <mferror.h>
#include <wrl.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr DWORD VideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    constexpr DWORD AllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
    constexpr auto OpenTimeout = std::chrono::seconds(15);

    // Formats Windows can turn into NV12 on every PC. H.264 last: webcams that have it also have MJPEG, which
    // has no delay.
    enum class Kind { Unknown, Plain, Mjpeg, H264 };

    Kind KindOf(const GUID& subtype)
    {
        for (const GUID& plain : { MFVideoFormat_NV12, MFVideoFormat_YUY2, MFVideoFormat_UYVY, MFVideoFormat_I420, MFVideoFormat_IYUV,
                                   MFVideoFormat_YV12, MFVideoFormat_RGB24, MFVideoFormat_RGB32 })
            if (subtype == plain) return Kind::Plain;
        if (subtype == MFVideoFormat_MJPG) return Kind::Mjpeg;
        return subtype == MFVideoFormat_H264 ? Kind::H264 : Kind::Unknown;
    }

    // BT.601 to BT.709, both 16-235. The same as FixSource in VideoEffects.cpp, in 1/65536.
    void ToBt709(const DecodedFrame& from, uint8_t* to)
    {
        auto clamp = [](int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); };
        uint8_t* toUV = to + size_t(from.width) * from.height;
        for (UINT32 y = 0; y < from.height; ++y)
        {
            const uint8_t* luma = from.y + size_t(y) * from.pitch;
            const uint8_t* uv = from.uv + size_t(y / 2) * from.pitch;
            uint8_t* out = to + size_t(y) * from.width;
            for (UINT32 x = 0; x < from.width; x += 2)
            {
                const int u = uv[x] - 128, v = uv[x + 1] - 128;
                const int add = -7573 * u - 13627 * v + 32768;
                out[x] = clamp((luma[x] * 65536 + add) >> 16);
                out[x + 1] = clamp((luma[x + 1] * 65536 + add) >> 16);
            }
            if (y % 2) continue;
            uint8_t* outUV = toUV + size_t(y / 2) * from.width;
            for (UINT32 x = 0; x < from.width; x += 2)
            {
                const int u = uv[x] - 128, v = uv[x + 1] - 128;
                outUV[x] = clamp((66758 * u + 7512 * v + 32768 + (128 << 16)) >> 16);
                outUV[x + 1] = clamp((4918 * u + 67196 * v + 32768 + (128 << 16)) >> 16);
            }
        }
    }
}

// Everything Media Foundation's threads touch. They may still come by after the webcam is closed.
struct WebcamReader::Shared
{
    std::mutex lock;
    std::condition_variable changed;
    bool cancelled = false;
    uint64_t session = 0; // counts openings, so that late answers of an earlier one are ignored
    ComPtr<IMFSourceReaderEx> reader;
    ComPtr<IMFSample> newest;
    HRESULT error = S_OK;
};

class WebcamReader::Callback
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFSourceReaderCallback>
{
public:
    Callback(std::shared_ptr<Shared> shared, uint64_t session) : m_shared(std::move(shared)), m_session(session) {}

    IFACEMETHODIMP OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override
    {
        ComPtr<IMFSourceReaderEx> reader;
        ComPtr<IMFSample> dropped; // let go of outside the lock
        {
            std::lock_guard lock(m_shared->lock);
            if (m_shared->session != m_session || !m_shared->reader) return S_OK;
            if (FAILED(status)) m_shared->error = status;
            else if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) m_shared->error = MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED;
            else if (sample)
            {
                dropped = m_shared->newest;
                m_shared->newest = sample;
            }
            if (SUCCEEDED(m_shared->error)) reader = m_shared->reader;
        }
        m_shared->changed.notify_all();
        if (!reader) return S_OK;
        HRESULT hr = reader->ReadSample(VideoStream, 0, nullptr, nullptr, nullptr, nullptr);
        if (FAILED(hr))
        {
            std::lock_guard lock(m_shared->lock);
            if (m_shared->session == m_session) m_shared->error = hr;
            m_shared->changed.notify_all();
        }
        return S_OK;
    }
    IFACEMETHODIMP OnFlush(DWORD) override { return S_OK; }
    IFACEMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

private:
    std::shared_ptr<Shared> m_shared;
    const uint64_t m_session;
};

WebcamReader::WebcamReader(WebcamDevices devices) : m_devices(std::move(devices)), m_shared(std::make_shared<Shared>()) {}

WebcamReader::~WebcamReader() { Close(); }

void WebcamReader::Cancel()
{
    {
        std::lock_guard lock(m_shared->lock);
        m_shared->cancelled = true;
    }
    m_shared->changed.notify_all();
}

HRESULT WebcamReader::Open(const std::wstring& id, const vcam::CameraFormat& capture, GpuDevice* gpu)
{
    Close(); // some webcams can only be used once at a time, even by the same app

    // A webcam can take long to answer, or never do. So another thread asks, and can be left behind.
    struct Opening
    {
        bool done = false, abandoned = false; // under Shared::lock
        HRESULT result = E_FAIL;
        ComPtr<IMFMediaSource> source;
    };
    auto opening = std::make_shared<Opening>();
    std::thread([opening, shared = m_shared, open = m_devices.open, id] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION);
        ComPtr<IMFMediaSource> source;
        HRESULT hr = open(id, &source);
        bool abandoned;
        {
            std::lock_guard lock(shared->lock);
            abandoned = opening->abandoned;
            opening->done = true;
            opening->result = SUCCEEDED(hr) && !source ? E_FAIL : hr;
            if (!abandoned) opening->source = source;
        }
        shared->changed.notify_all();
        if (abandoned && source) source->Shutdown();
        source.Reset();
        MFShutdown();
        CoUninitialize();
    }).detach();

    ComPtr<IMFMediaSource> source;
    {
        std::unique_lock lock(m_shared->lock);
        m_shared->changed.wait_for(lock, OpenTimeout, [&] { return opening->done || m_shared->cancelled; });
        if (!opening->done)
        {
            opening->abandoned = true;
            return m_shared->cancelled ? E_ABORT : HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        }
        source = std::move(opening->source);
        if (FAILED(opening->result)) return opening->result;
    }
    return OpenSource(source.Get(), capture, gpu);
}

HRESULT WebcamReader::OpenSource(IMFMediaSource* source, const vcam::CameraFormat& capture, GpuDevice* gpu)
{
    Close();
    m_source = source;

    HRESULT hr = CreateReader(gpu);
    GpuDevice* used = gpu;
    if (FAILED(hr) && gpu) hr = CreateReader(used = nullptr);
    if (FAILED(hr))
    {
        Close();
        return hr;
    }

    std::vector<WebcamFormat> h264;
    for (DWORD i = 0;; ++i)
    {
        ComPtr<IMFMediaType> type;
        if (FAILED(m_reader->GetNativeMediaType(VideoStream, i, &type))) break;
        GUID subtype{};
        UINT32 width = 0, height = 0, numerator = 0, denominator = 0;
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        const Kind kind = KindOf(subtype);
        if (kind == Kind::Unknown || FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)) ||
            FAILED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &numerator, &denominator)) || denominator == 0) continue;
        (kind == Kind::H264 ? h264 : m_formats).push_back({ width, height, double(numerator) / denominator, kind != Kind::Plain, i });
    }
    m_formats.insert(m_formats.end(), h264.begin(), h264.end());

    // The best one that really works, if possible on the graphics card.
    hr = MF_E_INVALIDMEDIATYPE;
    while (auto best = ChooseWebcamFormat(m_formats, capture))
    {
        m_format = *best;
        for (GpuDevice* device : { gpu, static_cast<GpuDevice*>(nullptr) })
        {
            if (device != used)
            {
                hr = CreateReader(device);
                used = device;
            }
            else hr = S_OK;
            if (SUCCEEDED(hr)) hr = UseFormat(m_formats[m_format]);
            if (SUCCEEDED(hr) || !device) break;
        }
        if (SUCCEEDED(hr)) break;
        m_formats.erase(m_formats.begin() + static_cast<ptrdiff_t>(m_format));
    }
    if (SUCCEEDED(hr)) hr = m_reader->ReadSample(VideoStream, 0, nullptr, nullptr, nullptr, nullptr);
    if (FAILED(hr)) Close();
    return hr;
}

HRESULT WebcamReader::CreateReader(GpuDevice* gpu)
{
    uint64_t session;
    ComPtr<IMFSourceReaderEx> old;
    {
        std::lock_guard lock(m_shared->lock);
        session = ++m_shared->session;
        old.Swap(m_shared->reader);
    }
    old.Reset();
    m_reader.Reset();

    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 5);
    if (FAILED(hr)) return hr;
    auto callback = Microsoft::WRL::Make<Callback>(m_shared, session);
    if (!callback) return E_OUTOFMEMORY;
    attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get());
    // The source is shut down in Close. It has to outlive a reader that couldn't do it on the graphics card.
    attributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE);
    attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    if (gpu)
    {
        attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, gpu->Manager());
    }
    ComPtr<IMFSourceReader> reader;
    hr = MFCreateSourceReaderFromMediaSource(m_source.Get(), attributes.Get(), &reader);
    if (SUCCEEDED(hr)) hr = reader.As(&m_reader);
    if (FAILED(hr)) return hr;
    std::lock_guard lock(m_shared->lock);
    m_shared->reader = m_reader;
    return S_OK;
}

HRESULT WebcamReader::UseFormat(const WebcamFormat& format)
{
    ComPtr<IMFMediaType> native, output;
    HRESULT hr = m_reader->GetNativeMediaType(VideoStream, format.index, &native);
    if (FAILED(hr)) return hr;
    m_reader->SetStreamSelection(AllStreams, FALSE);
    hr = m_reader->SetStreamSelection(VideoStream, TRUE);
    DWORD flags = 0;
    if (SUCCEEDED(hr)) hr = m_reader->SetNativeMediaType(VideoStream, native.Get(), &flags);
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&output);
    if (FAILED(hr)) return hr;

    UINT32 numerator = 0, denominator = 1;
    MFGetAttributeRatio(native.Get(), MF_MT_FRAME_RATE, &numerator, &denominator);
    m_width = format.width & ~1u;
    m_height = format.height & ~1u;
    output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, m_width, m_height);
    MFSetAttributeRatio(output.Get(), MF_MT_FRAME_RATE, numerator, denominator);
    MFSetAttributeRatio(output.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    output->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    output->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    output->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    hr = m_reader->SetCurrentMediaType(VideoStream, nullptr, output.Get());
    if (FAILED(hr)) return hr;

    // JPEG is always BT.601, whatever the webcam says. If others don't say, Windows goes by the size.
    GUID subtype{};
    native->GetGUID(MF_MT_SUBTYPE, &subtype);
    const UINT32 matrix = MFGetAttributeUINT32(native.Get(), MF_MT_YUV_MATRIX, MFVideoTransferMatrix_Unknown);
    m_bt601 = KindOf(subtype) == Kind::Mjpeg || matrix == MFVideoTransferMatrix_BT601 ||
              (matrix == MFVideoTransferMatrix_Unknown && format.height <= 576);

    ComPtr<IMFMediaType> current;
    m_stride = static_cast<LONG>(m_width);
    UINT32 stride = 0;
    if (SUCCEEDED(m_reader->GetCurrentMediaType(VideoStream, &current)) && SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) &&
        static_cast<LONG>(stride) >= static_cast<LONG>(m_width)) m_stride = static_cast<LONG>(stride);
    return S_OK;
}

HRESULT WebcamReader::Next(DWORD timeoutMs, const H264Decoder::FrameCallback& onFrame)
{
    {
        std::unique_lock lock(m_shared->lock);
        if (!m_shared->reader && !m_shared->cancelled) return MF_E_NOT_INITIALIZED;
        const bool arrived = m_shared->changed.wait_for(lock, std::chrono::milliseconds(timeoutMs),
            [&] { return m_shared->cancelled || m_shared->newest || FAILED(m_shared->error); });
        if (m_shared->cancelled) return E_ABORT;
        if (FAILED(m_shared->error)) return m_shared->error;
        if (!arrived) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        m_sample = std::move(m_shared->newest);
    }

    HRESULT hr = S_OK;
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFDXGIBuffer> onCard;
    DWORD buffers = 0;
    if (SUCCEEDED(m_sample->GetBufferCount(&buffers)) && buffers == 1 && SUCCEEDED(m_sample->GetBufferByIndex(0, &buffer)) && SUCCEEDED(buffer.As(&onCard)))
    {
        ComPtr<ID3D11Texture2D> texture;
        DecodedFrame frame;
        D3D11_TEXTURE2D_DESC desc{};
        if (SUCCEEDED(onCard->GetResource(IID_PPV_ARGS(&texture))) && SUCCEEDED(onCard->GetSubresourceIndex(&frame.subresource))) texture->GetDesc(&desc);
        if (desc.Format == DXGI_FORMAT_NV12 && desc.Width >= m_width && desc.Height >= m_height)
        {
            frame.texture = texture.Get();
            frame.width = m_width;
            frame.height = m_height;
            frame.bt601 = m_bt601;
            m_sample->GetSampleTime(&frame.timestamp);
            onFrame(frame);
            m_sample.Reset();
            return S_OK;
        }
    }
    hr = WithMemory(onFrame);
    m_sample.Reset();
    return hr;
}

HRESULT WebcamReader::ReadBack(const DecodedFrame&, const H264Decoder::FrameCallback& use) { return m_sample ? WithMemory(use) : E_UNEXPECTED; }

HRESULT WebcamReader::WithMemory(const H264Decoder::FrameCallback& use)
{
    DecodedFrame frame;
    frame.width = m_width;
    frame.height = m_height;
    m_sample->GetSampleTime(&frame.timestamp);

    ComPtr<IMFMediaBuffer> buffer;
    DWORD buffers = 0;
    HRESULT hr = m_sample->GetBufferCount(&buffers);
    if (SUCCEEDED(hr)) hr = buffers == 1 ? m_sample->GetBufferByIndex(0, &buffer) : m_sample->ConvertToContiguousBuffer(&buffer);
    if (FAILED(hr)) return hr;

    // rows: of brightness in the buffer; there can be more than the picture has.
    auto show = [&](const BYTE* data, LONG pitch, size_t length) {
        if (pitch < static_cast<LONG>(m_width)) return MF_E_INVALIDMEDIATYPE;
        const size_t rows = length / static_cast<size_t>(pitch) * 2 / 3;
        if (rows < m_height) return MF_E_BUFFERTOOSMALL;
        frame.y = data;
        frame.uv = data + rows * static_cast<size_t>(pitch);
        frame.pitch = pitch;
        if (m_bt601)
        {
            m_corrected.resize(size_t(m_width) * m_height * 3 / 2);
            ToBt709(frame, m_corrected.data());
            frame.y = m_corrected.data();
            frame.uv = frame.y + size_t(m_width) * m_height;
            frame.pitch = static_cast<LONG>(m_width);
        }
        use(frame);
        return S_OK;
    };
    ComPtr<IMF2DBuffer2> flat;
    BYTE *data = nullptr, *start = nullptr;
    LONG pitch = 0;
    DWORD length = 0;
    if (SUCCEEDED(buffer.As(&flat)) && SUCCEEDED(flat->Lock2DSize(MF2DBuffer_LockFlags_Read, &data, &pitch, &start, &length)))
    {
        hr = show(data, pitch, length - static_cast<size_t>(data - start));
        flat->Unlock2D();
        return hr;
    }
    hr = buffer->Lock(&data, nullptr, &length);
    if (FAILED(hr)) return hr;
    hr = show(data, m_stride, length);
    buffer->Unlock();
    return hr;
}

bool WebcamReader::WouldChange(const vcam::CameraFormat& capture) const
{
    const auto best = ChooseWebcamFormat(m_formats, capture);
    return best && *best != m_format;
}

void WebcamReader::Close()
{
    ComPtr<IMFSourceReaderEx> reader;
    ComPtr<IMFSample> newest;
    {
        std::lock_guard lock(m_shared->lock);
        ++m_shared->session;
        reader.Swap(m_shared->reader);
        newest.Swap(m_shared->newest);
        m_shared->error = S_OK;
    }
    newest.Reset();
    m_sample.Reset();
    if (m_source) m_source->Shutdown();
    reader.Reset();
    m_reader.Reset();
    m_source.Reset();
    m_formats.clear();
}
