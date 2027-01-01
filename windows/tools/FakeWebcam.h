#pragma once

// A webcam that only exists inside a test: a Media Foundation source with the formats, colours and faults the
// test asks for. No real camera is involved.

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <wincodec.h>
#include <wrl.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

struct FakeMode
{
    GUID subtype; // NV12, YUY2 or MJPG
    UINT32 width, height, fps;
    UINT32 matrix = MFVideoTransferMatrix_BT709; // 0 = not stated
    UINT32 range = MFNominalRange_16_235;        // 0 = not stated
};

// What the test sets and sees. Shared, because Media Foundation may keep the source a little longer.
struct FakeCamera
{
    std::vector<FakeMode> modes;
    // Top left, top right, bottom left, bottom right
    std::array<std::array<int, 3>, 4> colors{ { { 200, 40, 40 }, { 40, 180, 60 }, { 50, 60, 200 }, { 128, 128, 128 } } };
    std::atomic<bool> stripes{ false };  // brightness: upright stripes, 8 pixels each, to see if the room is hidden
    std::atomic<bool> hanging{ false };  // no more pictures, but no error either
    std::atomic<bool> unplugged{ false };
    std::atomic<bool> light{ false };    // started and not shut down
    std::atomic<int> mode{ -1 };         // the one it was started with
    std::atomic<int> opened{ 0 };
};

// RGB 0..255 to Y, U, V
inline std::array<double, 3> FakeYuv(const std::array<int, 3>& rgb, bool bt709, bool full)
{
    const double kr = bt709 ? 0.2126 : 0.299, kb = bt709 ? 0.0722 : 0.114;
    const double r = rgb[0] / 255.0, g = rgb[1] / 255.0, b = rgb[2] / 255.0;
    const double y = kr * r + (1 - kr - kb) * g + kb * b;
    const double u = (b - y) / (2 * (1 - kb)), v = (r - y) / (2 * (1 - kr));
    return { full ? y * 255 : 16 + y * 219, 128 + u * (full ? 255 : 224), 128 + v * (full ? 255 : 224) };
}

namespace fake
{
    using Microsoft::WRL::ComPtr;
    using namespace Microsoft::WRL;

    class Stream : public RuntimeClass<RuntimeClassFlags<ClassicCom>, ChainInterfaces<IMFMediaStream, IMFMediaEventGenerator>>
    {
    public:
        HRESULT RuntimeClassInitialize(std::shared_ptr<FakeCamera> camera, IMFMediaSource* source, IMFStreamDescriptor* descriptor)
        {
            m_camera = std::move(camera);
            m_source = source; // not counted: the source owns the stream
            m_descriptor = descriptor;
            return MFCreateEventQueue(&m_events);
        }

        void Start(int mode, const PROPVARIANT* time)
        {
            Stop();
            m_mode = m_camera->modes[mode];
            MakePicture();
            m_events->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, time);
            m_running = true;
            m_thread = std::thread([this] { Run(); });
        }

        void Stop()
        {
            {
                std::lock_guard lock(m_lock);
                m_running = false;
                m_requests.clear();
            }
            m_changed.notify_all();
            if (m_thread.joinable()) m_thread.join();
        }

        void Shutdown()
        {
            Stop();
            m_events->Shutdown();
        }

        IFACEMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override { return m_events->BeginGetEvent(callback, state); }
        IFACEMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override { return m_events->EndGetEvent(result, event); }
        IFACEMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override { return m_events->GetEvent(flags, event); }
        IFACEMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) override { return m_events->QueueEventParamVar(type, extended, status, value); }
        IFACEMETHODIMP GetMediaSource(IMFMediaSource** source) override { return m_source->QueryInterface(source); }
        IFACEMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override { return m_descriptor.CopyTo(descriptor); }
        IFACEMETHODIMP RequestSample(IUnknown* token) override
        {
            {
                std::lock_guard lock(m_lock);
                if (!m_running) return MF_E_INVALIDREQUEST;
                m_requests.push_back(token);
            }
            m_changed.notify_all();
            return S_OK;
        }

    private:
        void MakeJpeg()
        {
            const UINT32 w = m_mode.width, h = m_mode.height;
            std::vector<BYTE> bgr(size_t(w) * h * 3);
            for (UINT32 y = 0; y < h; ++y)
                for (UINT32 x = 0; x < w; ++x)
                    for (size_t c = 0; c < 3; ++c) bgr[(size_t(y) * w + x) * 3 + c] = static_cast<BYTE>(m_camera->colors[(y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0)][2 - c]);
            ComPtr<IWICImagingFactory> factory;
            ComPtr<IStream> stream;
            ComPtr<IWICBitmapEncoder> encoder;
            ComPtr<IWICBitmapFrameEncode> frame;
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
            CreateStreamOnHGlobal(nullptr, TRUE, &stream);
            factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder);
            encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
            encoder->CreateNewFrame(&frame, nullptr);
            frame->Initialize(nullptr);
            frame->SetSize(w, h);
            WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
            frame->SetPixelFormat(&format);
            frame->WritePixels(h, w * 3, static_cast<UINT>(bgr.size()), bgr.data());
            frame->Commit();
            encoder->Commit();
            STATSTG info{};
            stream->Stat(&info, STATFLAG_NONAME);
            m_picture.resize(info.cbSize.LowPart);
            stream->Seek({}, STREAM_SEEK_SET, nullptr);
            stream->Read(m_picture.data(), info.cbSize.LowPart, nullptr);
        }

        void MakePicture()
        {
            if (m_mode.subtype == MFVideoFormat_MJPG) return MakeJpeg();
            const UINT32 w = m_mode.width, h = m_mode.height;
            const bool nv12 = m_mode.subtype == MFVideoFormat_NV12;
            m_picture.resize(nv12 ? size_t(w) * h * 3 / 2 : size_t(w) * h * 2);
            std::array<std::array<BYTE, 3>, 4> yuv{};
            for (size_t i = 0; i < 4; ++i)
            {
                auto exact = FakeYuv(m_camera->colors[i], m_mode.matrix != MFVideoTransferMatrix_BT601, m_mode.range == MFNominalRange_0_255);
                for (size_t c = 0; c < 3; ++c) yuv[i][c] = static_cast<BYTE>(std::clamp(exact[c] + 0.5, 0.0, 255.0));
            }
            for (UINT32 y = 0; y < h; ++y)
                for (UINT32 x = 0; x + 1 < w; x += 2)
                {
                    auto c = yuv[(y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0)];
                    if (m_camera->stripes) c = { static_cast<BYTE>(x / 8 % 2 ? 235 : 16), 128, 128 };
                    if (nv12)
                    {
                        BYTE* luma = &m_picture[size_t(y) * w + x];
                        luma[0] = luma[1] = c[0];
                        if (y % 2) continue;
                        BYTE* chroma = &m_picture[size_t(w) * h + size_t(y / 2) * w + x];
                        chroma[0] = c[1];
                        chroma[1] = c[2];
                    }
                    else
                    {
                        BYTE* p = &m_picture[(size_t(y) * w + x) * 2];
                        p[0] = p[2] = c[0];
                        p[1] = c[1];
                        p[3] = c[2];
                    }
                }
        }

        void Run()
        {
            const auto interval = std::chrono::microseconds(1'000'000 / m_mode.fps);
            auto next = std::chrono::steady_clock::now() + interval;
            std::unique_lock lock(m_lock);
            while (m_running)
            {
                m_changed.wait_until(lock, next, [this] { return !m_running; });
                if (!m_running) return;
                while (next <= std::chrono::steady_clock::now()) next += interval;
                if (m_camera->unplugged)
                {
                    m_source->QueueEvent(MEError, GUID_NULL, MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED, nullptr);
                    return;
                }
                // A camera takes its pictures whether or not anybody asks for them.
                if (m_camera->hanging || m_requests.empty()) continue;
                ComPtr<IUnknown> token = m_requests.front();
                m_requests.pop_front();

                ComPtr<IMFMediaBuffer> buffer;
                BYTE* data = nullptr;
                const DWORD size = static_cast<DWORD>(m_picture.size());
                ComPtr<IMFSample> sample;
                if (FAILED(MFCreateMemoryBuffer(size, &buffer)) || FAILED(buffer->Lock(&data, nullptr, nullptr)) || FAILED(MFCreateSample(&sample))) return;
                memcpy(data, m_picture.data(), size);
                buffer->Unlock();
                buffer->SetCurrentLength(size);
                sample->AddBuffer(buffer.Get());
                sample->SetSampleTime(MFGetSystemTime());
                sample->SetSampleDuration(10'000'000 / m_mode.fps);
                if (token) sample->SetUnknown(MFSampleExtension_Token, token.Get());
                m_events->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
            }
        }

        std::shared_ptr<FakeCamera> m_camera;
        IMFMediaSource* m_source = nullptr;
        ComPtr<IMFStreamDescriptor> m_descriptor;
        ComPtr<IMFMediaEventQueue> m_events;
        FakeMode m_mode{};
        std::vector<BYTE> m_picture;
        std::mutex m_lock;
        std::condition_variable m_changed;
        std::deque<ComPtr<IUnknown>> m_requests;
        bool m_running = false;
        std::thread m_thread;
    };

    class Source : public RuntimeClass<RuntimeClassFlags<ClassicCom>, ChainInterfaces<IMFMediaSource, IMFMediaEventGenerator>>
    {
    public:
        HRESULT RuntimeClassInitialize(std::shared_ptr<FakeCamera> camera)
        {
            m_camera = std::move(camera);
            HRESULT hr = MFCreateEventQueue(&m_events);
            if (FAILED(hr)) return hr;
            std::vector<ComPtr<IMFMediaType>> types;
            for (const FakeMode& mode : m_camera->modes)
            {
                ComPtr<IMFMediaType> type;
                MFCreateMediaType(&type);
                type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                type->SetGUID(MF_MT_SUBTYPE, mode.subtype);
                MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, mode.width, mode.height);
                MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, mode.fps, 1);
                MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
                type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
                type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
                if (mode.subtype != MFVideoFormat_MJPG) type->SetUINT32(MF_MT_DEFAULT_STRIDE, mode.subtype == MFVideoFormat_NV12 ? mode.width : mode.width * 2);
                if (mode.matrix) type->SetUINT32(MF_MT_YUV_MATRIX, mode.matrix);
                if (mode.range) type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, mode.range);
                types.push_back(type);
            }
            std::vector<IMFMediaType*> list;
            for (auto& type : types) list.push_back(type.Get());
            ComPtr<IMFStreamDescriptor> descriptor;
            hr = MFCreateStreamDescriptor(1, static_cast<DWORD>(list.size()), list.data(), &descriptor);
            if (FAILED(hr)) return hr;
            ComPtr<IMFMediaTypeHandler> handler;
            descriptor->GetMediaTypeHandler(&handler);
            handler->SetCurrentMediaType(list[0]);
            IMFStreamDescriptor* descriptors[] = { descriptor.Get() };
            hr = MFCreatePresentationDescriptor(1, descriptors, &m_presentation);
            if (FAILED(hr)) return hr;
            m_presentation->SelectStream(0);
            ++m_camera->opened;
            return MakeAndInitialize<Stream>(&m_stream, m_camera, this, descriptor.Get());
        }

        IFACEMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override { return m_events->BeginGetEvent(callback, state); }
        IFACEMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override { return m_events->EndGetEvent(result, event); }
        IFACEMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override { return m_events->GetEvent(flags, event); }
        IFACEMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) override { return m_events->QueueEventParamVar(type, extended, status, value); }
        IFACEMETHODIMP GetCharacteristics(DWORD* flags) override
        {
            *flags = MFMEDIASOURCE_IS_LIVE;
            return S_OK;
        }
        IFACEMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) override
        {
            return m_shutdown ? MF_E_SHUTDOWN : m_presentation->Clone(descriptor);
        }
        IFACEMETHODIMP Start(IMFPresentationDescriptor* presentation, const GUID*, const PROPVARIANT*) override
        {
            if (m_shutdown) return MF_E_SHUTDOWN;
            BOOL selected = FALSE;
            ComPtr<IMFStreamDescriptor> descriptor;
            ComPtr<IMFMediaTypeHandler> handler;
            ComPtr<IMFMediaType> type;
            GUID subtype{};
            UINT32 w = 0, h = 0, n = 0, d = 1;
            if (FAILED(presentation->GetStreamDescriptorByIndex(0, &selected, &descriptor)) || FAILED(descriptor->GetMediaTypeHandler(&handler)) ||
                FAILED(handler->GetCurrentMediaType(&type))) return E_FAIL;
            type->GetGUID(MF_MT_SUBTYPE, &subtype);
            MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &n, &d);
            int mode = -1;
            for (size_t i = 0; i < m_camera->modes.size(); ++i)
            {
                const FakeMode& m = m_camera->modes[i];
                if (m.subtype == subtype && m.width == w && m.height == h && m.fps * d == n) mode = static_cast<int>(i);
            }
            if (mode < 0) return MF_E_INVALIDMEDIATYPE;
            m_camera->mode = mode;
            m_camera->light = true;
            PROPVARIANT time{};
            time.vt = VT_I8;
            time.hVal.QuadPart = MFGetSystemTime();
            m_events->QueueEventParamUnk(m_started ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, static_cast<IMFMediaStream*>(m_stream.Get()));
            m_started = true;
            m_events->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time);
            m_stream->Start(mode, &time);
            return S_OK;
        }
        IFACEMETHODIMP Stop() override
        {
            if (m_shutdown) return MF_E_SHUTDOWN;
            m_stream->Stop();
            m_camera->light = false;
            m_stream->QueueEvent(MEStreamStopped, GUID_NULL, S_OK, nullptr);
            return m_events->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
        }
        IFACEMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
        IFACEMETHODIMP Shutdown() override
        {
            if (m_shutdown.exchange(true)) return MF_E_SHUTDOWN;
            m_stream->Shutdown();
            m_camera->light = false;
            return m_events->Shutdown();
        }

    private:
        std::shared_ptr<FakeCamera> m_camera;
        ComPtr<IMFMediaEventQueue> m_events;
        ComPtr<IMFPresentationDescriptor> m_presentation;
        ComPtr<Stream> m_stream;
        bool m_started = false;
        std::atomic<bool> m_shutdown{ false };
    };
}

inline HRESULT OpenFakeWebcam(const std::shared_ptr<FakeCamera>& camera, IMFMediaSource** source)
{
    if (camera->unplugged) return MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED;
    if (camera->light) return MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED; // some webcams can only be used once at a time
    Microsoft::WRL::ComPtr<fake::Source> made;
    HRESULT hr = Microsoft::WRL::MakeAndInitialize<fake::Source>(&made, camera);
    return FAILED(hr) ? hr : made.CopyTo(source);
}
