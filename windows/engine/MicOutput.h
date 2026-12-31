#pragma once

// Plays the iPhone's sound into VB-CABLE, whose other end apps can pick as a microphone.

#include <windows.h>

#include <atomic>
#include <functional>
#include <thread>

#include "AudioBuffer.h"

class MicOutput
{
public:
    ~MicOutput() { Stop(); }

    // onCable is called on the sound thread when the cable becomes usable or goes away.
    void Start(std::function<void(bool)> onCable);
    void Stop();

    AudioBuffer& Buffer() { return m_buffer; }
    bool HasCable() const { return m_cable; }

private:
    void Run();
    bool Play(); // returns when stopping or when the cable is gone; false if there was no cable
    void SetCable(bool present);

    std::function<void(bool)> m_onCable;
    AudioBuffer m_buffer;
    std::atomic<bool> m_cable{ false };
    HANDLE m_stop = nullptr;
    std::thread m_thread;
};
