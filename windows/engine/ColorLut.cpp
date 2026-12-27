#include "ColorLut.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace
{
    constexpr uint32_t BuiltInSize = 33;
    constexpr uint32_t ResampledSize = 65;
    constexpr uint32_t Max3DSize = 129;
    constexpr uint32_t Max1DSize = 65536;
    constexpr LONGLONG MaxFileSize = 128 * 1024 * 1024;

    struct Rgb
    {
        float r = 0, g = 0, b = 0;
    };

    float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
    float Mix(float a, float b, float t) { return a + (b - a) * t; }
    Rgb Mix(Rgb a, Rgb b, float t) { return { Mix(a.r, b.r, t), Mix(a.g, b.g, t), Mix(a.b, b.b, t) }; }
    float Luma(Rgb c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
    Rgb Saturate(Rgb c, float amount) { float y = Luma(c); return Mix(Rgb{ y, y, y }, c, amount); }
    Rgb Scale(Rgb c, float r, float g, float b) { return { c.r * r, c.g * g, c.b * b }; }

    // S-curve through black, middle grey and white. amount 0..1.
    float Curve(float v, float amount)
    {
        v = Clamp01(v);
        return Mix(v, v * v * (3 - 2 * v), amount);
    }
    Rgb Curve(Rgb c, float amount) { return { Curve(c.r, amount), Curve(c.g, amount), Curve(c.b, amount) }; }

    // Lifts black and lowers white, like a faded print.
    Rgb Fade(Rgb c, float black, float white) { return { Mix(black, white, c.r), Mix(black, white, c.g), Mix(black, white, c.b) }; }

    // Adds one tint to the shadows and another to the highlights.
    Rgb SplitTone(Rgb c, Rgb shadows, Rgb highlights)
    {
        float y = Clamp01(Luma(c));
        float s = (1 - y) * (1 - y) * std::min(1.0f, y * 6), h = y * y * std::min(1.0f, (1 - y) * 6);
        return { c.r + shadows.r * s + highlights.r * h, c.g + shadows.g * s + highlights.g * h, c.b + shadows.b * s + highlights.b * h };
    }

    struct Filter
    {
        const wchar_t* name;
        Rgb (*apply)(Rgb);
    };

    const Filter Filters[colorlut::FilterCount] = {
        { L"Natural pop", [](Rgb c) { return Saturate(Curve(c, 0.25f), 1.12f); } },
        { L"Vivid", [](Rgb c) { return Saturate(Curve(c, 0.45f), 1.35f); } },
        { L"Golden hour", [](Rgb c) { return Saturate(Scale(Curve(c, 0.15f), 1.06f, 1.0f, 0.86f), 1.08f); } },
        { L"Cool morning", [](Rgb c) { return Saturate(Scale(Curve(c, 0.15f), 0.94f, 1.0f, 1.07f), 0.95f); } },
        { L"Cinema", [](Rgb c) { return SplitTone(Saturate(Curve(c, 0.4f), 1.05f), { -0.10f, 0.02f, 0.10f }, { 0.08f, 0.02f, -0.08f }); } },
        { L"Film", [](Rgb c) { return Fade(SplitTone(Saturate(Curve(c, 0.35f), 0.88f), { 0, 0.02f, 0.04f }, { 0.05f, 0.02f, -0.04f }), 0.045f, 0.97f); } },
        { L"Vintage", [](Rgb c) { return Fade(Scale(Saturate(c, 0.7f), 1.05f, 0.98f, 0.82f), 0.09f, 0.95f); } },
        { L"Soft", [](Rgb c) { return Fade(Saturate(c, 0.85f), 0.05f, 1.0f); } },
        { L"Black and white", [](Rgb c) { float y = Curve(Luma(c), 0.2f); return Rgb{ y, y, y }; } },
        { L"Noir", [](Rgb c) { float y = Curve(Curve(Luma(c), 1.0f), 0.4f); return Rgb{ y, y, y }; } },
    };

    uint16_t ToUnorm(float v) { return static_cast<uint16_t>(std::lround(Clamp01(v) * 65535)); }

    template <typename Function>
    std::shared_ptr<const ColorLut> Bake(uint32_t size, Function&& apply)
    {
        auto lut = std::make_shared<ColorLut>();
        lut->size = size;
        lut->rgba.reserve(size_t(size) * size * size * 4);
        const float step = 1.0f / (size - 1);
        for (uint32_t b = 0; b < size; ++b)
            for (uint32_t g = 0; g < size; ++g)
                for (uint32_t r = 0; r < size; ++r)
                {
                    Rgb out = apply(Rgb{ r * step, g * step, b * step });
                    lut->rgba.insert(lut->rgba.end(), { ToUnorm(out.r), ToUnorm(out.g), ToUnorm(out.b), 65535 });
                }
        return lut;
    }

    // Splits a line into words.
    std::vector<std::string_view> Words(std::string_view line)
    {
        std::vector<std::string_view> words;
        size_t pos = 0;
        while ((pos = line.find_first_not_of(" \t", pos)) != std::string_view::npos)
        {
            size_t end = std::min(line.find_first_of(" \t", pos), line.size());
            words.push_back(line.substr(pos, end - pos));
            pos = end;
        }
        return words;
    }

    // Always uses a decimal point, whatever the Windows region says.
    bool Number(std::string_view word, float& value)
    {
        if (!word.empty() && word[0] == '+') word.remove_prefix(1);
        auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
        return error == std::errc() && end == word.data() + word.size() && std::isfinite(value);
    }

    bool Triple(const std::vector<std::string_view>& words, size_t first, Rgb& value)
    {
        return words.size() == first + 3 && Number(words[first], value.r) && Number(words[first + 1], value.g) && Number(words[first + 2], value.b);
    }

    // Position on a table axis: the two grid points around it and the weight of the second one.
    struct Axis
    {
        uint32_t low, high;
        float weight;
        Axis(float v, float min, float max, uint32_t size)
        {
            float pos = Clamp01((v - min) / (max - min)) * (size - 1);
            low = std::min(static_cast<uint32_t>(pos), size - 1);
            high = std::min(low + 1, size - 1);
            weight = pos - low;
        }
    };
}

const wchar_t* colorlut::FilterName(int id)
{
    return id >= 1 && id <= FilterCount ? Filters[id - 1].name : nullptr;
}

std::shared_ptr<const ColorLut> colorlut::BuiltIn(int id)
{
    if (id < 1 || id > FilterCount) return nullptr;
    return Bake(BuiltInSize, Filters[id - 1].apply);
}

std::shared_ptr<const ColorLut> colorlut::Parse(std::string_view text, std::wstring& error)
{
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);

    uint32_t size1D = 0, size3D = 0;
    Rgb min{ 0, 0, 0 }, max{ 1, 1, 1 };
    std::vector<Rgb> values;
    int lineNumber = 0;

    auto fail = [&](const std::wstring& message) { error = message; return nullptr; };
    auto failLine = [&](const wchar_t* message) { return fail(std::wstring(message) + L" (line " + std::to_wstring(lineNumber) + L")."); };

    while (!text.empty())
    {
        // Lines end with LF, CRLF or (old Macs) CR.
        size_t end = std::min(text.find_first_of("\r\n"), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + (text.substr(end).starts_with("\r\n") ? 2 : 1), text.size()));
        ++lineNumber;

        auto words = Words(line);
        if (words.empty() || words[0][0] == '#') continue;
        const std::string_view key = words[0];

        if (key == "LUT_3D_SIZE" || key == "LUT_1D_SIZE")
        {
            const bool is3D = key == "LUT_3D_SIZE";
            float size = 0;
            if (words.size() != 2 || !Number(words[1], size) || size != std::floor(size) || size < 2) return failLine(L"The size of the table isn't valid");
            if (size1D || size3D) return fail(L"This file has more than one table. Export it as a single 3D LUT.");
            if (size > (is3D ? Max3DSize : Max1DSize)) return fail(L"This table is too large. Export it with 65 points or fewer.");
            (is3D ? size3D : size1D) = static_cast<uint32_t>(size);
            values.reserve(is3D ? size_t(size3D) * size3D * size3D : size1D);
        }
        else if (key == "DOMAIN_MIN" || key == "DOMAIN_MAX")
        {
            if (!Triple(words, 1, key == "DOMAIN_MIN" ? min : max)) return failLine(L"The input range isn't valid");
        }
        else if (key == "LUT_3D_INPUT_RANGE" || key == "LUT_1D_INPUT_RANGE")
        {
            float low = 0, high = 0;
            if (words.size() != 3 || !Number(words[1], low) || !Number(words[2], high)) return failLine(L"The input range isn't valid");
            min = { low, low, low };
            max = { high, high, high };
        }
        else if ((key[0] >= 'A' && key[0] <= 'Z') || (key[0] >= 'a' && key[0] <= 'z'))
        {
            continue; // TITLE and keywords of other programs
        }
        else
        {
            Rgb value;
            if (!Triple(words, 0, value)) return failLine(L"This isn't a valid colour");
            const size_t expected = size3D ? size_t(size3D) * size3D * size3D : size1D;
            if (expected == 0) return fail(L"This isn't a .cube colour file.");
            if (values.size() == expected) return fail(L"The file has more colours than it should. It may be damaged.");
            values.push_back(value);
        }
    }

    if (!size1D && !size3D) return fail(L"This isn't a .cube colour file.");
    if (values.size() != (size3D ? size_t(size3D) * size3D * size3D : size1D)) return fail(L"The file is incomplete. Download or export it again.");
    if (!(max.r > min.r && max.g > min.g && max.b > min.b)) return fail(L"The input range of this file isn't valid.");

    if (size1D)
    {
        return Bake(ResampledSize, [&](Rgb c) {
            Axis r(c.r, min.r, max.r, size1D), g(c.g, min.g, max.g, size1D), b(c.b, min.b, max.b, size1D);
            return Rgb{ Mix(values[r.low].r, values[r.high].r, r.weight), Mix(values[g.low].g, values[g.high].g, g.weight),
                        Mix(values[b.low].b, values[b.high].b, b.weight) };
        });
    }

    const bool standardRange = min.r == 0 && min.g == 0 && min.b == 0 && max.r == 1 && max.g == 1 && max.b == 1;
    if (standardRange)
    {
        auto lut = std::make_shared<ColorLut>();
        lut->size = size3D;
        lut->rgba.reserve(values.size() * 4);
        for (const Rgb& v : values) lut->rgba.insert(lut->rgba.end(), { ToUnorm(v.r), ToUnorm(v.g), ToUnorm(v.b), 65535 });
        return lut;
    }
    return Bake(std::max(size3D, ResampledSize), [&](Rgb c) {
        Axis r(c.r, min.r, max.r, size3D), g(c.g, min.g, max.g, size3D), b(c.b, min.b, max.b, size3D);
        auto at = [&](uint32_t x, uint32_t y, uint32_t z) { return values[(size_t(z) * size3D + y) * size3D + x]; };
        auto plane = [&](uint32_t z) {
            return Mix(Mix(at(r.low, g.low, z), at(r.high, g.low, z), r.weight), Mix(at(r.low, g.high, z), at(r.high, g.high, z), r.weight), g.weight);
        };
        return Mix(plane(b.low), plane(b.high), b.weight);
    });
}

std::shared_ptr<const ColorLut> colorlut::Load(const wchar_t* path, std::wstring& error)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        error = L"The file can't be opened.";
        return nullptr;
    }
    LARGE_INTEGER size{};
    std::string text;
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart <= MaxFileSize;
    if (ok)
    {
        text.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr) && read == text.size();
    }
    CloseHandle(file);
    if (!ok)
    {
        error = L"The file can't be read.";
        return nullptr;
    }
    return Parse(text, error);
}
