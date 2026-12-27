#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// A 3D colour lookup table: maps every RGB colour to another one. Built-in filters and the .cube
// files made for colour grading both end up as one of these.
struct ColorLut
{
    uint32_t size = 0;           // grid points per axis
    std::vector<uint16_t> rgba;  // size^3 entries of 4 x 16 bit; red changes fastest, then green, then blue
};

// Colour adjustments, applied before (contrast, saturation) and after (vignette) the table.
struct ColorSettings
{
    float strength = 1;   // 0..1: how much of the table's effect to use
    float contrast = 0;   // -1..1
    float saturation = 0; // -1..1 (-1 = black and white)
    float vignette = 0;   // 0..1: darker corners
};

namespace colorlut
{
    // Built-in filters are numbered 1..FilterCount.
    inline constexpr int FilterCount = 10;
    const wchar_t* FilterName(int id); // nullptr when there's no such filter
    std::shared_ptr<const ColorLut> BuiltIn(int id);

    // Reads a .cube file (1D or 3D). Returns nullptr and a message for the user if it can't be used.
    std::shared_ptr<const ColorLut> Parse(std::string_view text, std::wstring& error);
    std::shared_ptr<const ColorLut> Load(const wchar_t* path, std::wstring& error);
}
