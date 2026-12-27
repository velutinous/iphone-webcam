// ColorTest: checks .cube files, the built-in filters and the GPU colour step, and times it at 4K.
// Exit code 0 = all checks passed.

#include "../engine/ColorLut.h"
#include "../engine/GpuDevice.h"
#include "../engine/VideoEffects.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void Expect(const char* name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    }

    struct Rgb { double r, g, b; };

    // Colour of a table entry nearest to a colour on the grid.
    Rgb At(const ColorLut& lut, uint32_t r, uint32_t g, uint32_t b)
    {
        const uint16_t* p = &lut.rgba[((size_t(b) * lut.size + g) * lut.size + r) * 4];
        return { p[0] / 65535.0, p[1] / 65535.0, p[2] / 65535.0 };
    }
    bool Near(Rgb a, Rgb b, double tolerance)
    {
        return std::abs(a.r - b.r) <= tolerance && std::abs(a.g - b.g) <= tolerance && std::abs(a.b - b.b) <= tolerance;
    }

    std::string Cube(int size, Rgb (*f)(Rgb), const char* header = "", const char* newline = "\n")
    {
        std::string text = std::string("TITLE \"Test look\"") + newline + "# comment" + newline + header + "LUT_3D_SIZE " + std::to_string(size) + newline + newline;
        for (int b = 0; b < size; ++b) for (int g = 0; g < size; ++g) for (int r = 0; r < size; ++r)
        {
            Rgb c = f({ double(r) / (size - 1), double(g) / (size - 1), double(b) / (size - 1) });
            char line[96];
            snprintf(line, sizeof(line), "%.6f %.6f %.6f%s", c.r, c.g, c.b, newline);
            text += line;
        }
        return text;
    }
    Rgb Same(Rgb c) { return c; }
    Rgb Swap(Rgb c) { return { c.b, c.r, c.g }; } // shows mixed-up axes

    bool Refused(const std::string& text, const wchar_t* reason)
    {
        std::wstring error;
        bool ok = !colorlut::Parse(text, error) && error.find(reason) != std::wstring::npos;
        if (!ok) printf("     message: %ls\n", error.c_str());
        return ok;
    }

    void TestFiles()
    {
        std::wstring error;
        auto lut = colorlut::Parse(Cube(17, Swap), error);
        Expect("3D file", lut && lut->size == 17 && Near(At(*lut, 16, 0, 0), { 0, 1, 0 }, 1e-4) && Near(At(*lut, 0, 16, 0), { 0, 0, 1 }, 1e-4) && Near(At(*lut, 0, 0, 8), { 0.5, 0, 0 }, 1e-4));
        lut = colorlut::Parse("\xEF\xBB\xBF" + Cube(5, Swap, "", "\r\n"), error);
        Expect("Windows line endings and byte order mark", lut && lut->size == 5);
        Expect("old Mac line endings", colorlut::Parse(Cube(5, Swap, "", "\r"), error) != nullptr);
        std::string noNewline = Cube(3, Same);
        noNewline.pop_back();
        Expect("no line break at the end", colorlut::Parse(noNewline, error) != nullptr);
        lut = colorlut::Parse("LUT_1D_SIZE 3\n0 0 0\n+2.5e-1\t0.5 0.75\n1 1 1\n", error);
        Expect("1D file", lut && Near(At(*lut, 32, 32, 32), { 0.25, 0.5, 0.75 }, 1e-4) && Near(At(*lut, 16, 16, 16), { 0.125, 0.25, 0.375 }, 1e-4));
        lut = colorlut::Parse(Cube(9, Same, "DOMAIN_MIN 0 0 0\nDOMAIN_MAX 2 2 2\n"), error);
        Expect("other input range", lut && Near(At(*lut, 64, 64, 64), { 0.5, 0.5, 0.5 }, 1e-4));

        Expect("not a cube file", Refused("<html><body>404</body></html>", L"") && Refused("hello world\n", L"isn't a .cube") && Refused("", L"isn't a .cube"));
        std::string cut = Cube(9, Same);
        Expect("incomplete file", Refused(cut.substr(0, cut.size() / 2 - cut.substr(0, cut.size() / 2).size() + cut.rfind('\n', cut.size() / 2)), L"incomplete"));
        Expect("too many colours", Refused(Cube(3, Same) + "0 0 0\n", L"more colours"));
        Expect("too large", Refused("LUT_3D_SIZE 4000000000\n", L"too large"));
        Expect("bad size", Refused("LUT_3D_SIZE 1\n", L"size") && Refused("LUT_3D_SIZE -5\n", L"size") && Refused("LUT_3D_SIZE nan\n", L"size"));
        Expect("bad number", Refused("LUT_3D_SIZE 2\n0 0 nan\n", L"line 2") && Refused("LUT_3D_SIZE 2\n0,5 0,5 0,5\n", L"line 2"));
        Expect("bad range", Refused(Cube(2, Same, "DOMAIN_MAX 0 0 0\n"), L"range"));
        Expect("missing file", !colorlut::Load(L"does-not-exist.cube", error) && !error.empty());
    }

    void TestFilters()
    {
        bool all = true, extremes = true;
        for (int id = 1; id <= colorlut::FilterCount; ++id)
        {
            auto lut = colorlut::BuiltIn(id);
            all &= lut && colorlut::FilterName(id) && lut->rgba.size() == size_t(33) * 33 * 33 * 4;
            Rgb black = At(*lut, 0, 0, 0), white = At(*lut, 32, 32, 32);
            // Black must stay dark, white bright, and grey must get steadily brighter (no banding or inversion).
            extremes &= std::max({ black.r, black.g, black.b }) < 0.12 && std::min({ white.r, white.g, white.b }) > 0.75;
            double last = -1;
            for (uint32_t i = 0; i < 33; ++i)
            {
                Rgb c = At(*lut, i, i, i);
                double y = 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
                extremes &= y > last - 1e-4;
                last = y;
            }
        }
        Expect("all built-in filters exist", all && !colorlut::BuiltIn(0) && !colorlut::FilterName(0) && !colorlut::FilterName(colorlut::FilterCount + 1));
        Expect("filters keep black dark, white bright, greys in order", extremes);
    }

    struct Yuv { double y, u, v; };
    Yuv FromRgb(Rgb c)
    {
        double y = 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
        return { y * 219 + 16, (c.b - y) / 1.8556 * 224 + 128, (c.r - y) / 1.5748 * 224 + 128 };
    }

    void TestGpu()
    {
        GpuDevice gpu;
        VideoEffects effects;
        if (FAILED(gpu.Create()) || FAILED(effects.Initialize(&gpu, 1920, 1080)))
        {
            printf("SKIP GPU checks (no usable graphics card)\n");
            return;
        }
        printf("GPU: %ls\n", gpu.AdapterName().c_str());

        // Eight patches in a row, 1080p.
        const Rgb patches[8] = { { 0, 0, 0 }, { 1, 1, 1 }, { 0.5, 0.5, 0.5 }, { 0.8, 0.2, 0.2 }, { 0.2, 0.7, 0.3 }, { 0.2, 0.3, 0.8 }, { 0.85, 0.65, 0.55 }, { 0.3, 0.25, 0.2 } };
        auto make = [&](int w, int h, std::vector<uint8_t>& data) {
            data.resize(size_t(w) * h * 3 / 2);
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) data[size_t(y) * w + x] = uint8_t(std::lround(FromRgb(patches[x * 8 / w]).y));
            for (int y = 0; y < h / 2; ++y) for (int x = 0; x < w / 2; ++x)
            {
                Yuv c = FromRgb(patches[x * 16 / w]);
                data[size_t(w) * h + size_t(y) * w + x * 2] = uint8_t(std::lround(c.u));
                data[size_t(w) * h + size_t(y) * w + x * 2 + 1] = uint8_t(std::lround(c.v));
            }
            DecodedFrame frame;
            frame.y = data.data();
            frame.uv = data.data() + size_t(w) * h;
            frame.pitch = w;
            frame.width = w;
            frame.height = h;
            return frame;
        };
        std::vector<uint8_t> data;
        DecodedFrame frame = make(1920, 1080, data);

        std::vector<Yuv> result(8);
        auto run = [&](const FrameParams& params, int row) {
            return SUCCEEDED(effects.Process(frame, params, [&](const uint8_t* y, UINT yp, const uint8_t* uv, UINT uvp) {
                for (int i = 0; i < 8; ++i)
                {
                    int x = 120 + i * 240;
                    result[i] = { double(y[size_t(row) * yp + x]), double(uv[size_t(row / 2) * uvp + x]), double(uv[size_t(row / 2) * uvp + x + 1]) };
                }
            }));
        };
        auto matches = [&](Rgb (*f)(Rgb), double tolerance) {
            double worst = 0;
            for (int i = 0; i < 8; ++i)
            {
                Yuv want = FromRgb(f(patches[i]));
                worst = std::max({ worst, std::abs(want.y - result[i].y), std::abs(want.u - result[i].u), std::abs(want.v - result[i].v) });
            }
            printf("     largest difference: %.2f of 255\n", worst);
            return worst <= tolerance;
        };

        FrameParams params;
        params.hasFaceInfo = true;
        Expect("no filter: colours unchanged", run(params, 540) && matches(Same, 0.51));
        std::wstring error;
        params.effects.lut = colorlut::Parse(Cube(33, Same), error);
        Expect("neutral file: colours unchanged", run(params, 540) && matches(Same, 1.6));
        params.effects.lut = colorlut::Parse(Cube(33, Swap), error);
        Expect("file swaps colours the right way round", run(params, 540) && matches(Swap, 2.1));
        params.effects.color.strength = 0.5f;
        Expect("half strength", run(params, 540) && matches([](Rgb c) { Rgb s = Swap(c); return Rgb{ (c.r + s.r) / 2, (c.g + s.g) / 2, (c.b + s.b) / 2 }; }, 2.1));
        params.effects.lut.reset();
        params.effects.color = {};
        params.effects.color.saturation = -1;
        Expect("saturation off is black and white", run(params, 540) && std::all_of(result.begin(), result.end(), [](Yuv c) { return std::abs(c.u - 128) <= 1 && std::abs(c.v - 128) <= 1; }));
        params.effects.color = {};
        params.effects.color.contrast = 0.6f;
        run(params, 540);
        Expect("contrast keeps grey, darkens dark", std::abs(result[2].y - 126) <= 2 && result[7].y < FromRgb(patches[7]).y - 5);
        params.effects.color = {};
        params.effects.color.vignette = 1;
        bool middle = run(params, 540) && std::abs(result[3].y - FromRgb(patches[3]).y) <= 2;
        Expect("darker corners, same middle", middle && run(params, 2) && result[1].y < 200);

        // The badge: only its own corner changes, and mirroring or colours leave it alone.
        auto picture = [&](const FrameParams& p) {
            std::vector<uint8_t> out;
            effects.Process(frame, p, [&](const uint8_t* y, UINT yp, const uint8_t*, UINT) {
                for (int r = 0; r < 1080; ++r) out.insert(out.end(), y + size_t(r) * yp, y + size_t(r) * yp + 1920);
            });
            return out;
        };
        params.effects.color = {};
        std::vector<uint8_t> without = picture(params);
        params.effects.badge = true;
        std::vector<uint8_t> with = picture(params);
        int left = 1920, top = 1080, right = -1, bottom = -1;
        uint8_t brightest = 0;
        for (int y = 0; y < 1080; ++y) for (int x = 0; x < 1920; ++x)
        {
            if (with[size_t(y) * 1920 + x] == without[size_t(y) * 1920 + x]) continue;
            left = std::min(left, x); right = std::max(right, x); top = std::min(top, y); bottom = std::max(bottom, y);
            brightest = std::max(brightest, with[size_t(y) * 1920 + x]);
        }
        printf("     badge: %d x %d at %d, %d\n", right - left + 1, bottom - top + 1, left, top);
        Expect("badge is medium-sized, bottom right", left > 1300 && right < 1920 - 30 && top > 900 && bottom < 1080 - 30 && right - left > 200 && bottom - top > 60);
        Expect("badge text is white", brightest >= 230);
        params.effects.mirror = true;
        params.effects.color.saturation = -1;
        params.effects.color.contrast = 1;
        std::vector<uint8_t> changed = picture(params);
        int text = 0, same = 0;
        for (size_t i = 0; i < with.size(); ++i)
            if (with[i] >= 230 && without[i] < 200) { ++text; same += std::abs(changed[i] - with[i]) <= 8; }
        Expect("mirror and colours don't change the badge", text > 500 && same == text);

        // Worst case: 4K in and out, colour table, retouching.
        std::vector<uint8_t> data4K;
        frame = make(3840, 2160, data4K);
        effects.SetOutputSize(3840, 2160);
        auto time = [&](const FrameParams& p) {
            std::vector<double> ms;
            for (int i = 0; i < 90; ++i)
            {
                auto start = std::chrono::steady_clock::now();
                if (FAILED(effects.Process(frame, p, [](const uint8_t*, UINT, const uint8_t*, UINT) {}))) return 1e9;
                if (i >= 15) ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            std::sort(ms.begin(), ms.end());
            return ms[ms.size() / 2];
        };
        FrameParams plain, graded;
        plain.hasFaceInfo = graded.hasFaceInfo = true;
        graded.effects.lut = colorlut::BuiltIn(5);
        graded.effects.badge = true;
        graded.effects.color.contrast = 0.2f;
        graded.effects.color.vignette = 0.3f;
        double before = time(plain), after = time(graded);
        printf("4K frame: %.1f ms without colours, %.1f ms with filter, contrast, vignette and badge\n", before, after);
        Expect("fast enough for 4K at 30 fps", after < 33.3 / 2);
    }
}

int main()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);
    TestFiles();
    TestFilters();
    TestGpu();
    MFShutdown();
    printf(g_failures ? "%d check(s) failed\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
