#pragma once

#include "H264Decoder.h"
#include "WebcamChoice.h"
#include "WebcamList.h"

#include <mfreadwrite.h>

#include <memory>

// Opens one webcam and hands out its newest picture as NV12 (BT.709, 16-235), on the graphics card if gpu is
// given and it can. Used by one thread, except for Cancel.
class WebcamReader
{
public:
    explicit WebcamReader(WebcamDevices devices = {});
    ~WebcamReader();

    // capture: what would be ideal. Ends early after Cancel, even if the webcam doesn't answer.
    HRESULT Open(const std::wstring& id, const vcam::CameraFormat& capture, GpuDevice* gpu);
    HRESULT OpenSource(IMFMediaSource* source, const vcam::CameraFormat& capture, GpuDevice* gpu);
    // Waits for a picture newer than the last one; older ones it missed are dropped.
    // ERROR_TIMEOUT after timeoutMs, E_ABORT after Cancel.
    HRESULT Next(DWORD timeoutMs, const H264Decoder::FrameCallback& onFrame);
    // Inside onFrame: the same picture in normal memory.
    HRESULT ReadBack(const DecodedFrame& frame, const H264Decoder::FrameCallback& use);
    // Ends Open and Next, now and from now on. From any thread.
    void Cancel();
    // True if another of the webcam's formats fits this better than the one in use.
    bool WouldChange(const vcam::CameraFormat& capture) const;
    void Close(); // the light goes off

private:
    struct Shared;
    class Callback;

    HRESULT CreateReader(GpuDevice* gpu);
    HRESULT UseFormat(const WebcamFormat& format);
    HRESULT WithMemory(const H264Decoder::FrameCallback& use);

    WebcamDevices m_devices;
    std::shared_ptr<Shared> m_shared;
    Microsoft::WRL::ComPtr<IMFMediaSource> m_source;
    Microsoft::WRL::ComPtr<IMFSourceReaderEx> m_reader;
    Microsoft::WRL::ComPtr<IMFSample> m_sample; // the one being shown
    std::vector<WebcamFormat> m_formats;        // those that can be used
    size_t m_format = 0;
    UINT32 m_width = 0, m_height = 0;
    LONG m_stride = 0;
    bool m_bt601 = false; // Windows corrects the range of the colours, but not this
    std::vector<uint8_t> m_corrected;
};
