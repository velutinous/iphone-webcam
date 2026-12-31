// FrameTest: checks the moving frames around the picture: every style draws, moves, takes its colour and size,
// leaves the middle to the camera, stays under a cover and costs nothing when it's off. Then times them.
// With --pictures <folder> it also saves one .bmp of every style, to look at.
// Exit code 0 = all checks passed.

#include "../engine/GpuDevice.h"
#include "../engine/VelvetEngine.h"
#include "../engine/VideoEffects.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void Expect(const std::string& name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name.c_str());
    }

    struct Planes
    {
        int width = 0, height = 0;
        std::vector<uint8_t> y, uv;
        bool operator==(const Planes&) const = default;
    };

    // Average difference of the brightness and colour inside a part of the picture (0..1).
    double Difference(const Planes& a, const Planes& b, double left, double top, double right, double bottom)
    {
        double sum = 0;
        int count = 0;
        for (int y = int(top * a.height); y < int(bottom * a.height); ++y) for (int x = int(left * a.width); x < int(right * a.width); ++x, ++count)
        {
            const size_t c = size_t(y / 2) * a.width + (x & ~1);
            sum += std::abs(a.y[size_t(y) * a.width + x] - b.y[size_t(y) * a.width + x]) + std::abs(a.uv[c] - b.uv[c]) + std::abs(a.uv[c + 1] - b.uv[c + 1]);
        }
        return sum / std::max(count, 1);
    }

    void Save(const std::string& path, const Planes& p)
    {
        BITMAPFILEHEADER file{ 0x4D42, 0, 0, 0, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) };
        BITMAPINFOHEADER info{ sizeof(info), p.width, -p.height, 1, 32, BI_RGB };
        std::vector<uint8_t> pixels(size_t(p.width) * p.height * 4);
        for (int y = 0; y < p.height; ++y) for (int x = 0; x < p.width; ++x)
        {
            const size_t c = size_t(y / 2) * p.width + (x & ~1);
            const double l = (p.y[size_t(y) * p.width + x] - 16) / 219.0, u = (p.uv[c] - 128) / 224.0, v = (p.uv[c + 1] - 128) / 224.0;
            const double rgb[] = { l + 1.8556 * u, l - 0.187324 * u - 0.468124 * v, l + 1.5748 * v };
            for (int i = 0; i < 3; ++i) pixels[(size_t(y) * p.width + x) * 4 + i] = uint8_t(std::clamp(rgb[i], 0.0, 1.0) * 255 + 0.5);
        }
        FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") || !f) return;
        fwrite(&file, sizeof(file), 1, f);
        fwrite(&info, sizeof(info), 1, f);
        fwrite(pixels.data(), 1, pixels.size(), f);
        fclose(f);
    }

    struct Style { const char* name; uint32_t color; };
    const Style Styles[] = { {}, { "Hellfire", 0xFF5A0F }, { "Magma", 0xFF4A0A }, { "Neon tube", 0xFF2FC0 }, { "Neon waves", 0xC02CFF }, { "Storm", 0x3C8CFF },
                             { "Black smoke", 0xC9CED6 }, { "Cyber", 0xFFD60A }, { "Galaxy", 0xA03CFF }, { "Red ops", 0xFF1A24 }, { "Toxic", 0x2DFF4E } };
    static_assert(ARRAYSIZE(Styles) == AnimatedFrame::Count);

    AnimatedFrame Make(int style, float time, bool nameBar = true)
    {
        AnimatedFrame f;
        f.style = style;
        f.time = time;
        f.nameBar = nameBar;
        const uint32_t rgb = style > 0 && style < AnimatedFrame::Count ? Styles[style].color : 0xFFFFFF;
        for (int i = 0; i < 3; ++i) f.color[i] = ((rgb >> (16 - 8 * i)) & 0xFF) / 255.0f;
        return f;
    }

    struct Camera
    {
        std::vector<uint8_t> data;
        DecodedFrame frame;
        Camera(int w, int h) : data(size_t(w) * h * 3 / 2)
        {
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) data[size_t(y) * w + x] = uint8_t(50 + 90 * y / h);
            for (int y = 0; y < h / 2; ++y) for (int x = 0; x < w; ++x) data[size_t(w) * h + size_t(y) * w + x] = x & 1 ? 112 : 142;
            frame.y = data.data(); frame.uv = data.data() + size_t(w) * h; frame.pitch = w; frame.width = w; frame.height = h;
        }
    };
}

int main(int argc, char** argv)
{
    const std::string folder = argc > 2 && !strcmp(argv[1], "--pictures") ? argv[2] : "";

    // Nothing the app sends may break the engine.
    for (int style : { -1, 0, 1, 10, 11, INT32_MAX, INT32_MIN }) VELVET_SetAnimatedFrame(style, NAN, INFINITY, -5, 0xFFFFFFFF, TRUE);
    VELVET_SetAnimatedFrame(0, 1, 1, 1, 0, FALSE);

    GpuDevice gpu;
    VideoEffects effects;
    if (FAILED(gpu.Create()) || FAILED(effects.Initialize(&gpu, 1920, 1080)))
    {
        printf("SKIP GPU checks (no usable graphics card)\n");
        return 0;
    }
    int outW = 1920, outH = 1080;
    double longest = 0; // a picture, while a frame was being prepared
    // Waits until the moving frame is there; the app shows the picture without it meanwhile.
    auto run = [&](const DecodedFrame& frame, const AnimatedFrame& f, std::shared_ptr<const OverlayImage> overlay = nullptr, bool mirror = false) {
        FrameParams p;
        p.hasFaceInfo = true;
        p.effects.frame = f;
        p.effects.overlay = overlay;
        p.effects.mirror = mirror;
        Planes out;
        for (;;)
        {
            const auto start = std::chrono::steady_clock::now();
            const HRESULT hr = effects.Process(frame, p, [&](const uint8_t* y, UINT yp, const uint8_t* uv, UINT uvp) {
                out = { outW, outH, std::vector<uint8_t>(size_t(outW) * outH), std::vector<uint8_t>(size_t(outW) * outH / 2) };
                for (int r = 0; r < outH; ++r) memcpy(&out.y[size_t(r) * outW], y + size_t(r) * yp, outW);
                for (int r = 0; r < outH / 2; ++r) memcpy(&out.uv[size_t(r) * outW], uv + size_t(r) * uvp, outW);
            });
            if (FAILED(hr)) return Planes{};
            if (!effects.IsFrameLoading()) return out;
            longest = std::max(longest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            Sleep(5);
        }
    };

    Camera camera(1920, 1080);
    const Planes plain = run(camera.frame, {});
    Expect("off: exactly the camera's picture", plain.width && !memcmp(plain.y.data(), camera.data.data(), plain.y.size()) && !memcmp(plain.uv.data(), camera.data.data() + plain.y.size(), plain.uv.size()));
    Expect("unknown styles draw nothing", run(camera.frame, Make(-3, 1)) == plain && run(camera.frame, Make(AnimatedFrame::Count, 1)) == plain);

    OverlaySlot slot;
    const std::vector<uint32_t> cover(64 * 36, 0xFF402030);
    slot.Set(reinterpret_cast<const uint8_t*>(cover.data()), 64, 36, 256);
    const Planes covered = run(camera.frame, {}, slot.Get());

    for (int s = 1; s < AnimatedFrame::Count; ++s)
    {
        const std::string name = Styles[s].name;
        const auto start = std::chrono::steady_clock::now();
        const Planes first = run(camera.frame, Make(s, 5));
        printf("     %s: first picture after %.0f ms\n", name.c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        if (!first.width)
        {
            Expect(name + " draws", false);
            continue;
        }
        if (!folder.empty()) Save(folder + "/" + std::to_string(s) + ".bmp", first);
        double middle = 0, moves = 0;
        for (float t : { 5.0f, 5.4f, 31.0f, 1799.0f })
        {
            const Planes now = run(camera.frame, Make(s, t));
            middle = std::max(middle, Difference(plain, now, 0.35, 0.30, 0.65, 0.60)); // where the face is
            moves = std::max(moves, Difference(first, now, 0, 0, 1, 1));
        }
        const double border = Difference(plain, first, 0, 0, 1, 0.05);
        printf("     border %.1f, middle %.3f, movement %.2f\n", border, middle, moves);
        Expect(name + " draws a border", border > 15);
        Expect(name + " leaves the middle to the camera", middle < 0.5);
        Expect(name + " moves", moves > 0.15);
        Expect(name + " looks the same at the same time", run(camera.frame, Make(s, 5)) == first);
        AnimatedFrame other = Make(s, 5);
        std::swap(other.color[0], other.color[2]);
        other.color[1] = 1;
        Expect(name + " takes another colour", Difference(first, run(camera.frame, other), 0, 0, 1, 1) > 0.3);
        AnimatedFrame wide = Make(s, 5);
        wide.size = 1.5f;
        Expect(name + " takes another size", Difference(first, run(camera.frame, wide), 0, 0, 1, 1) > 1);
        Expect(name + " without a name has no bar", Difference(first, run(camera.frame, Make(s, 5, false)), 0.35, 0.86, 0.65, 0.93) > 5);
        Expect(name + " stays under a cover", run(camera.frame, Make(s, 5), slot.Get()) == covered);
        // The camera's picture is the same on the left and right, so nothing may change.
        Expect(name + " isn't mirrored with the camera", Difference(first, run(camera.frame, Make(s, 5), nullptr, true), 0, 0, 1, 1) < 0.1);
    }
    printf("     longest picture while a frame was prepared: %.0f ms\n", longest);
    Expect("the picture goes on while a frame is prepared", longest < 100);
    Expect("off again: exactly the camera's picture", run(camera.frame, {}) == plain);

    // Only the time with the frame minus the time without it says what the frame costs.
    double slowest = 0;
    for (auto [w, h] : { std::pair{ 1920, 1080 }, { 3840, 2160 } })
    {
        effects.SetOutputSize(w, h);
        outW = w; outH = h;
        Camera now(w, h);
        printf("     %d x %d, middle of 60 frames:", w, h);
        double without = 0;
        for (int s = 0; s < AnimatedFrame::Count; ++s)
        {
            run(now.frame, Make(s, 0)); // ready before the time counts
            std::vector<double> ms;
            for (int i = 0; i < 68; ++i)
            {
                FrameParams p;
                p.hasFaceInfo = true;
                p.effects.frame = Make(s, i / 30.0f);
                const auto start = std::chrono::steady_clock::now();
                effects.Process(now.frame, p, [](const uint8_t*, UINT, const uint8_t*, UINT) {});
                if (i >= 8) ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            std::nth_element(ms.begin(), ms.begin() + ms.size() / 2, ms.end());
            const double typical = ms[ms.size() / 2];
            if (s == 0) without = typical;
            else slowest = std::max(slowest, typical);
            printf(s == 0 ? " off %.1f ms" : ", %.1f", typical);
            if (s) printf(" %s", Styles[s].name);
        }
        printf(" (without a frame %.1f)\n", without);
    }
    printf("     slowest %.1f ms; at 60 fps there are 16.7, at 30 fps 33.3\n", slowest);

    printf(g_failures ? "%d checks FAILED\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
