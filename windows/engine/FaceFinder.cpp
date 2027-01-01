#include "FaceFinder.h"

#include <unknwn.h>
#include <robuffer.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.FaceAnalysis.h>
#include <winrt/Windows.Storage.Streams.h>

#include <cstring>

using winrt::Windows::Graphics::Imaging::BitmapPixelFormat;
using winrt::Windows::Graphics::Imaging::SoftwareBitmap;
using winrt::Windows::Media::FaceAnalysis::FaceDetector;

namespace
{
    constexpr ULONGLONG IntervalMs = 150;
    constexpr size_t PictureBytes = size_t(FaceFinder::Width) * FaceFinder::Height * 3 / 2;
}

FaceFinder::~FaceFinder()
{
    {
        std::lock_guard lock(m_lock);
        m_stopping = true;
    }
    m_changed.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

bool FaceFinder::Start()
{
    std::unique_lock lock(m_lock);
    if (m_state != State::Off) return m_state != State::Failed;
    m_state = State::Starting;
    m_thread = std::thread([this] { Run(); });
    m_changed.wait(lock, [this] { return m_state != State::Starting; });
    return m_state != State::Failed;
}

bool FaceFinder::Wants() const
{
    std::lock_guard lock(m_lock);
    return m_state == State::Idle && GetTickCount64() - m_lastPicture >= IntervalMs;
}

void FaceFinder::Submit(std::vector<uint8_t> nv12)
{
    if (nv12.size() != PictureBytes) return;
    {
        std::lock_guard lock(m_lock);
        if (m_state != State::Idle) return;
        m_picture = std::move(nv12);
        m_lastPicture = GetTickCount64();
        m_state = State::Busy;
    }
    m_changed.notify_all();
}

std::optional<std::vector<NormRect>> FaceFinder::Take()
{
    std::lock_guard lock(m_lock);
    return std::exchange(m_result, std::nullopt);
}

void FaceFinder::Run()
{
    auto enter = [this](State state) {
        {
            std::lock_guard lock(m_lock);
            m_state = state;
        }
        m_changed.notify_all();
    };
    FaceDetector detector{ nullptr };
    try
    {
        winrt::init_apartment();
        if (FaceDetector::IsSupported() && FaceDetector::IsBitmapPixelFormatSupported(BitmapPixelFormat::Nv12)) detector = FaceDetector::CreateAsync().get();
    }
    catch (const winrt::hresult_error&) {}
    if (!detector) return enter(State::Failed);
    enter(State::Idle);

    std::unique_lock lock(m_lock);
    for (;;)
    {
        m_changed.wait(lock, [this] { return m_stopping || m_state == State::Busy; });
        if (m_stopping) break;
        const std::vector<uint8_t> picture = std::move(m_picture);
        lock.unlock();
        std::optional<std::vector<NormRect>> result;
        try
        {
            winrt::Windows::Storage::Streams::Buffer buffer(static_cast<uint32_t>(picture.size()));
            memcpy(buffer.data(), picture.data(), picture.size());
            buffer.Length(static_cast<uint32_t>(picture.size()));
            auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(buffer, BitmapPixelFormat::Nv12, Width, Height);
            result.emplace();
            for (const auto& face : detector.DetectFacesAsync(bitmap).get())
            {
                const auto box = face.FaceBox();
                result->push_back({ float(box.X) / Width, float(box.Y) / Height, float(box.Width) / Width, float(box.Height) / Height });
            }
        }
        catch (const winrt::hresult_error&) { result.reset(); } // the next picture may work again
        lock.lock();
        if (result) m_result = std::move(result);
        m_state = State::Idle;
    }
    lock.unlock();
    detector = nullptr;
    winrt::uninit_apartment();
}
