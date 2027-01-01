#pragma once

#include "Effects.h"

#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

// Finds faces on this PC, for webcams (an iPhone finds them by itself). Uses the detector that comes with
// Windows, on a thread of its own, about as often as the iPhone does.
class FaceFinder
{
public:
    static constexpr uint32_t Width = 640, Height = 360; // the size of the pictures it takes

    ~FaceFinder();
    bool Start(); // false: Windows has no detector on this PC
    bool Wants() const; // true when it's time for another picture
    void Submit(std::vector<uint8_t> nv12);      // Width x Height; doesn't wait for the result
    std::optional<std::vector<NormRect>> Take(); // a new result, once. An empty list: nobody there

private:
    void Run();

    mutable std::mutex m_lock;
    std::condition_variable m_changed;
    std::thread m_thread;
    enum class State { Off, Starting, Idle, Busy, Failed } m_state = State::Off;
    bool m_stopping = false;
    ULONGLONG m_lastPicture = 0;
    std::vector<uint8_t> m_picture;
    std::optional<std::vector<NormRect>> m_result;
};
