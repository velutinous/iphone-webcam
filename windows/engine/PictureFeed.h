#pragma once

#include "Effects.h"
#include "H264Decoder.h"
#include "../common/SharedFrame.h"

#include <chrono>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

class Engine;

// Takes the pictures of one connection and does everything that happens to them on this PC: framing, effects,
// output and statistics. Made for every connection anew and used by one thread.
class PictureFeed
{
public:
    // Gives a picture that's on the graphics card in normal memory.
    using ReadBack = std::function<void(const DecodedFrame&, const H264Decoder::FrameCallback&)>;

    // webcam: this PC finds the people and blurs the room; an iPhone does that itself.
    PictureFeed(Engine& engine, ReadBack readBack, bool webcam);

    // Detected faces in parts of the picture (0..1), a few times a second.
    void SetFaces(std::vector<NormRect> faces);
    // outline: the people in this very picture, or null. Never one of another picture: that would show the room.
    void Show(const DecodedFrame& frame, std::unique_ptr<Outline> outline);
    // Call it often. bytes: received since the last call. Updates the engine's status every second.
    void Report(uint64_t bytes);

private:
    void WriteFallback(const DecodedFrame& frame, bool hidden, const OverlayImage* overlay);

    Engine& m_engine;
    ReadBack m_readBack;
    const bool m_webcam;

    uint32_t m_frames = 0;
    uint64_t m_bytes = 0;
    UINT32 m_width = 0, m_height = 0;
    ULONGLONG m_lastReport;
    vcam::CameraFormat m_appliedFormat{};
    std::chrono::steady_clock::time_point m_lastFrameTime = std::chrono::steady_clock::now();
    double m_frameTime = 0; // of the moving frame
    std::vector<uint8_t> m_blank;

    // The last faces and their estimated velocity, so that masks and framing can be extrapolated between
    // detections (about 6 per second).
    std::vector<NormRect> m_faces, m_previousFaces, m_predicted;
    std::vector<std::pair<float, float>> m_faceVelocity;
    bool m_hasFaces = false; // SetFaces was called; otherwise nothing is known about faces
    ULONGLONG m_lastFacesTick = 0;
};
