#include "Engine.h"
#include "PictureFeed.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr ULONGLONG FaceDataMaxAgeMs = 1000;
    constexpr ULONGLONG FrameOnceTimeoutMs = 3000;
    constexpr ULONGLONG LeaveBackgroundMs = 500;
}

PictureFeed::PictureFeed(Engine& engine, ReadBack readBack, bool webcam)
    : m_engine(engine), m_readBack(std::move(readBack)), m_webcam(webcam), m_lastReport(GetTickCount64())
{
    m_engine.m_tracker.Reset();
    std::lock_guard lock(m_engine.m_colorLock);
    m_engine.m_shownCrop = {};
}

// Without the effects there is no way to cut people out, so the whole picture is hidden.
// Overlays are still drawn: one of them may be there to cover the camera.
void PictureFeed::WriteFallback(const DecodedFrame& frame, bool hidden, const OverlayImage* overlay)
{
    if (hidden)
    {
        const size_t pixels = size_t(frame.width) * frame.height;
        m_blank.assign(pixels * 3 / 2, 128);
        std::fill_n(m_blank.begin(), pixels, uint8_t(16));
        DecodedFrame black;
        black.y = m_blank.data();
        black.uv = m_blank.data() + pixels;
        black.pitch = static_cast<LONG>(frame.width);
        black.width = frame.width;
        black.height = frame.height;
        m_engine.m_writer.Write(black, overlay);
        return;
    }
    if (frame.texture) m_readBack(frame, [&](const DecodedFrame& cpu) { m_engine.m_writer.Write(cpu, overlay); });
    else m_engine.m_writer.Write(frame, overlay);
}

void PictureFeed::Show(const DecodedFrame& frame, std::unique_ptr<Outline> outline)
{
    ++m_frames;
    if (m_width != frame.width || m_height != frame.height)
    {
        // Report the size at once, not with the next statistics, so the app shows the picture.
        std::lock_guard lock(m_engine.m_lock);
        m_engine.m_width = static_cast<int32_t>(frame.width);
        m_engine.m_height = static_cast<int32_t>(frame.height);
    }
    m_width = frame.width;
    m_height = frame.height;

    auto now = std::chrono::steady_clock::now();
    double dt = std::chrono::duration<double>(now - m_lastFrameTime).count();
    m_lastFrameTime = now;

    // Apply a changed output format on this (the only writing) thread.
    vcam::CameraFormat format = m_engine.OutputFormat();
    if (!(format == m_appliedFormat))
    {
        m_engine.m_writer.SetOutputSize(format.width, format.height);
        if (m_engine.m_effects.IsReady()) m_engine.m_effects.SetOutputSize(format.width, format.height);
        m_appliedFormat = format;
    }

    std::shared_ptr<const BackgroundImage> background;
    const std::shared_ptr<const OverlayImage> overlay = m_engine.m_overlay.Get();
    int blur = 0;
    if (m_webcam)
    {
        // Both at once: while switching from one to the other, one of them is always on.
        std::lock_guard lock(m_engine.m_colorLock);
        m_engine.m_leaving.reset();
        background = m_engine.m_background;
        blur = m_engine.m_blur;
    }
    else
    {
        std::lock_guard lock(m_engine.m_colorLock);
        if (outline) m_engine.m_outlineExpectedSince = 0;
        // An outline says whether its frame is blurred. Without outlines, all there is to go by is time.
        if (m_engine.m_leaving && (outline ? outline->blurred : GetTickCount64() - m_engine.m_leavingSince > LeaveBackgroundMs)) m_engine.m_leaving.reset();
        background = m_engine.m_background ? m_engine.m_background : m_engine.m_leaving;
    }

    const bool hidden = background != nullptr || blur > 0;
    if (!m_engine.m_effects.IsReady())
    {
        WriteFallback(frame, hidden, overlay.get());
        return;
    }

    ULONGLONG age = GetTickCount64() - m_lastFacesTick;
    bool fresh = m_hasFaces && age < FaceDataMaxAgeMs;
    m_predicted.clear();
    if (fresh)
    {
        float seconds = std::min(age, 300ULL) / 1000.0f;
        for (size_t i = 0; i < m_faces.size(); ++i)
        {
            NormRect f = m_faces[i];
            f.x += m_faceVelocity[i].first * seconds;
            f.y += m_faceVelocity[i].second * seconds;
            m_predicted.push_back(f);
        }
    }

    // On-demand framing: frame the faces once they're visible (give up after a few seconds).
    if (m_engine.m_frameOncePending)
    {
        if (fresh && m_engine.m_tracker.FrameOnce(m_predicted, m_engine.m_tightness))
        {
            m_engine.m_framingMode = static_cast<int>(FramingMode::Hold);
            m_engine.m_frameOncePending = false;
        }
        else if (GetTickCount64() - m_engine.m_frameOnceTick > FrameOnceTimeoutMs)
        {
            m_engine.m_frameOncePending = false;
        }
    }

    FrameParams params;
    params.crop = m_engine.m_tracker.Update(m_predicted, fresh, static_cast<FramingMode>(m_engine.m_framingMode.load()), m_engine.m_tightness, dt);
    params.effects.mirror = m_engine.m_mirror;
    params.effects.badge = m_engine.m_badge;
    params.effects.background = background;
    params.effects.blur = blur;
    params.effects.overlay = overlay;
    params.outline = outline.get();
    params.effects.rotate180 = m_engine.m_rotate180;
    params.effects.redness = m_engine.m_redness;
    params.effects.smoothing = m_engine.m_smoothing;
    {
        std::lock_guard lock(m_engine.m_colorLock);
        params.effects.lut = m_engine.m_lut;
        params.effects.color = m_engine.m_color;
        params.effects.light = m_engine.m_light;
        params.effects.frame = m_engine.m_frame;
        // Starts again now and then, because movements get jerky once the number is large.
        m_frameTime = std::fmod(m_frameTime + std::clamp(dt, 0.0, 0.1) * m_engine.m_frameSpeed, 1800.0);
        params.effects.frame.time = static_cast<float>(m_frameTime);
        m_engine.m_shownCrop = params.crop;
    }
    params.faces = m_predicted;
    params.hasFaceInfo = m_hasFaces;

    HRESULT result = m_engine.m_effects.Process(frame, params, [&](const uint8_t* y, UINT yPitch, const uint8_t* uv, UINT uvPitch) {
        m_engine.m_writer.WriteOutput(y, yPitch, uv, uvPitch);
    });
    if (FAILED(result)) WriteFallback(frame, hidden, overlay.get());
}

void PictureFeed::SetFaces(std::vector<NormRect> faces)
{
    m_faces.clear();
    for (const NormRect& f : faces)
    {
        // The boxes can extend past the picture's edge: clamp the edges, not origin and size,
        // so faces at the border don't get shifted.
        float x0 = std::clamp(f.x, 0.0f, 1.0f), y0 = std::clamp(f.y, 0.0f, 1.0f);
        float x1 = std::clamp(f.x + f.w, 0.0f, 1.0f), y1 = std::clamp(f.y + f.h, 0.0f, 1.0f);
        NormRect r{ x0, y0, x1 - x0, y1 - y0 };
        if (r.w > 0.005f && r.h > 0.005f) m_faces.push_back(r);
    }
    // Largest faces first, so the effects pipeline keeps the most important ones.
    std::sort(m_faces.begin(), m_faces.end(), [](const NormRect& a, const NormRect& b) { return a.w * a.h > b.w * b.h; });

    // Velocity per face from the nearest face in the previous detection.
    ULONGLONG tick = GetTickCount64();
    float interval = (tick - m_lastFacesTick) / 1000.0f;
    m_faceVelocity.assign(m_faces.size(), { 0.0f, 0.0f });
    if (m_hasFaces && interval > 0.02f && interval < 0.6f)
    {
        for (size_t i = 0; i < m_faces.size(); ++i)
        {
            float best = m_faces[i].w; // only match faces that moved less than their width
            for (const NormRect& p : m_previousFaces)
            {
                float dx = m_faces[i].cx() - p.cx(), dy = m_faces[i].cy() - p.cy();
                float distance = std::sqrt(dx * dx + dy * dy);
                if (distance < best)
                {
                    best = distance;
                    m_faceVelocity[i] = { (m_faces[i].x - p.x) / interval, (m_faces[i].y - p.y) / interval };
                }
            }
        }
    }
    m_previousFaces = m_faces;
    m_hasFaces = true;
    m_lastFacesTick = tick;
}

void PictureFeed::Report(uint64_t bytes)
{
    m_bytes += bytes;
    ULONGLONG now = GetTickCount64();
    if (now - m_lastReport >= 1000)
    {
        std::lock_guard lock(m_engine.m_lock);
        double seconds = (now - m_lastReport) / 1000.0;
        m_engine.m_fps = static_cast<int32_t>(m_frames / seconds + 0.5);
        m_engine.m_kbps = static_cast<int32_t>(m_bytes * 8 / 1000 / seconds);
        m_engine.m_width = static_cast<int32_t>(m_width);
        m_engine.m_height = static_cast<int32_t>(m_height);
        m_engine.m_faces = !m_hasFaces ? -1 : (now - m_lastFacesTick < FaceDataMaxAgeMs ? static_cast<int32_t>(m_faces.size()) : 0);
        m_engine.m_message = L"Streaming";
        m_frames = 0;
        m_bytes = 0;
        m_lastReport = now;
    }
}
