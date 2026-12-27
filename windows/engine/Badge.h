#pragma once

#include <stdint.h>
#include <vector>

// The small "Velvet" badge shown on the picture (the user can turn it off).
struct BadgeImage
{
    uint32_t width = 0, height = 0; // both even; empty if it couldn't be drawn
    std::vector<uint32_t> bgra;     // premultiplied alpha
};

BadgeImage RenderBadge(uint32_t height);
