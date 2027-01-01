#pragma once

#include "WebcamChoice.h"

#include <mfidl.h>

#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// The webcams Windows knows, without Velvet's own camera and infrared ones. Doesn't open any.
std::vector<Webcam> ListWebcams();
// Opens the webcam with this ID. Can take seconds; its light may come on.
HRESULT OpenWebcam(const std::wstring& id, IMFMediaSource** source);

// Where webcams come from. A test puts its own in.
struct WebcamDevices
{
    std::function<std::vector<Webcam>()> list = ListWebcams;
    std::function<HRESULT(const std::wstring& id, IMFMediaSource** source)> open = OpenWebcam;
};

// Keeps the list up to date in the background, so asking for it never waits.
class WebcamList
{
public:
    void Start(std::function<std::vector<Webcam>()> list);
    void Stop();
    std::vector<Webcam> Snapshot();

private:
    std::mutex m_lock;
    std::condition_variable m_changed;
    std::thread m_thread;
    bool m_running = false;
    std::vector<Webcam> m_webcams;
};
