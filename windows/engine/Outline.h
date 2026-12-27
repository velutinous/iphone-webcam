#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Where the people are in a frame, sent by the iPhone with that frame (message type 3).
struct Outline
{
    uint32_t width = 0, height = 0; // 0 x 0: the iPhone couldn't make one for this frame
    bool blurred = false;           // the iPhone blurred the background of this frame
    std::vector<uint8_t> pixels;    // 0 = background ... 255 = person; covers the whole frame
};

inline constexpr uint32_t MaxOutlineSide = 1024;

// Payload: u8 flags (1 = blurred) | u16 BE width | u16 BE height | runs of (u8 length - 1, u8 value). Returns false if it's damaged.
inline bool ReadOutline(const uint8_t* data, size_t length, Outline& outline)
{
    outline.width = outline.height = 0;
    outline.pixels.clear();
    outline.blurred = false;
    if (length < 5) return false;
    outline.blurred = (data[0] & 1) != 0;
    const uint32_t width = (uint32_t(data[1]) << 8) | data[2], height = (uint32_t(data[3]) << 8) | data[4];
    if (width == 0 && height == 0) return length == 5;
    if (width == 0 || height == 0 || width > MaxOutlineSide || height > MaxOutlineSide || length % 2 != 1) return false;

    const size_t count = size_t(width) * height;
    outline.pixels.reserve(count);
    for (size_t i = 5; i < length; i += 2)
    {
        const size_t run = size_t(data[i]) + 1;
        if (run > count - outline.pixels.size()) break;
        outline.pixels.insert(outline.pixels.end(), run, data[i + 1]);
        if (outline.pixels.size() == count && i + 2 == length)
        {
            outline.width = width;
            outline.height = height;
            return true;
        }
    }
    outline.pixels.clear();
    return false;
}
