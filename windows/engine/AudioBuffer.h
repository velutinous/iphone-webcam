#pragma once

// Sound from the iPhone waits here for the sound card: 48 kHz, mono, 16-bit. It holds just enough to
// ride out uneven arrival, and skips ahead when too much piles up, so the voice stays with the picture.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <utility>

class AudioBuffer
{
public:
    static constexpr size_t SampleRate = 48000;
    static constexpr size_t StartFrames = SampleRate * 40 / 1000; // collected before playing starts
    static constexpr size_t MaxFrames = SampleRate * 150 / 1000;

    void Push(const uint8_t* data, size_t bytes)
    {
        std::lock_guard lock(m_lock);
        if (m_muted) return;
        size_t count = bytes / 2;
        if (count > MaxFrames) // only the newest part can be used
        {
            data += (count - MaxFrames) * 2;
            count = MaxFrames;
        }
        for (size_t i = 0; i < count; ++i)
        {
            int16_t sample;
            memcpy(&sample, data + i * 2, sizeof(sample));
            m_samples.push_back(sample);
            m_peak = std::max(m_peak, std::abs(static_cast<int>(sample)));
        }
        if (m_samples.size() > MaxFrames) m_samples.erase(m_samples.begin(), m_samples.end() - StartFrames);
    }

    void Pull(int16_t* out, size_t frames)
    {
        std::lock_guard lock(m_lock);
        if (!m_playing && m_samples.size() >= StartFrames) m_playing = true;
        const size_t count = m_playing ? std::min(frames, m_samples.size()) : 0;
        std::copy_n(m_samples.begin(), count, out);
        m_samples.erase(m_samples.begin(), m_samples.begin() + count);
        std::fill(out + count, out + frames, int16_t(0));
        if (count < frames) m_playing = false;
    }

    void SetMuted(bool muted)
    {
        std::lock_guard lock(m_lock);
        if (muted == m_muted) return;
        m_muted = muted;
        ClearLocked();
    }

    void Clear()
    {
        std::lock_guard lock(m_lock);
        ClearLocked();
    }

    // Loudest sound since the last call, 0..1.
    float Level()
    {
        std::lock_guard lock(m_lock);
        return std::exchange(m_peak, 0) / 32768.0f;
    }

    size_t Buffered() const
    {
        std::lock_guard lock(m_lock);
        return m_samples.size();
    }

private:
    void ClearLocked()
    {
        m_samples.clear();
        m_playing = false;
        m_peak = 0;
    }

    mutable std::mutex m_lock;
    std::deque<int16_t> m_samples;
    bool m_playing = false;
    bool m_muted = false;
    int m_peak = 0;
};
