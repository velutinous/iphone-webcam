#pragma once

#include "Outline.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Finds the people in a picture on this PC, for webcams (an iPhone does it by itself and sends the outline).
// Runs a small model (MediaPipe Selfie Segmentation) on the processor with ONNX Runtime, which is only
// loaded when it's needed. Used from one thread at a time; give that one a camera's priority (MMCSS "Capture"),
// or a busy PC makes single pictures take many times longer.
class PersonFinder
{
public:
    static constexpr uint32_t Width = 256, Height = 144; // the size the model works with

    PersonFinder();
    ~PersonFinder();

    // folder: where onnxruntime.dll and person.onnx are. Returns false and the reason if they can't be used.
    bool Start(const std::wstring& folder, std::wstring& error);
    // nv12: the whole picture as Width x Height (BT.709 video range). Returns false and a 0 x 0 outline if
    // it can't be done. Finding nobody isn't an error.
    bool Find(const std::vector<uint8_t>& nv12, Outline& outline);
    // Forgets the last picture. Call it when the next one doesn't follow right after.
    void Reset();

private:
    struct Model;
    std::unique_ptr<Model> m_model;
    std::vector<float> m_last;
};
