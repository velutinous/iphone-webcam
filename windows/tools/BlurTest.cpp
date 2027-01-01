// BlurTest: checks the blurred room that webcams get on this PC: nothing of the room stays sharp, the person
// does, and the person's colours don't glow into the room. Then times it. Exit code 0 = all checks passed.

#include "../engine/GpuDevice.h"
#include "../engine/VideoEffects.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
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

    constexpr uint8_t RedY = 63, RedU = 102, RedV = 240;

    // Blurring has only half as much to average at the picture's edge, so a trace of the last stripe stays there.
    constexpr double AtEdge = 0.06;

    struct Box { int x0, y0, x1, y1; };

    struct Planes
    {
        int width = 0, height = 0;
        std::vector<uint8_t> y, uv;
        bool operator==(const Planes&) const = default;
        int Y(int px, int py) const { return y[size_t(py) * width + px]; }
        int U(int px, int py) const { return uv[size_t(py / 2) * width + (px & ~1)]; }
        int V(int px, int py) const { return uv[size_t(py / 2) * width + (px & ~1) + 1]; }
        DecodedFrame Frame() const
        {
            DecodedFrame f;
            f.y = y.data();
            f.uv = uv.data();
            f.pitch = width;
            f.width = width;
            f.height = height;
            return f;
        }
    };

    // The room: upright black and white stripes, 8 pixels each. In it a red block: the person.
    Planes Picture(int width, int height, Box person)
    {
        Planes p{ width, height, std::vector<uint8_t>(size_t(width) * height), std::vector<uint8_t>(size_t(width) * height / 2, 128) };
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x)
        {
            const bool red = x >= person.x0 && x < person.x1 && y >= person.y0 && y < person.y1;
            p.y[size_t(y) * width + x] = red ? RedY : x / 8 % 2 ? 235 : 16;
            if (red) p.uv[size_t(y / 2) * width + x] = x % 2 ? RedV : RedU;
        }
        return p;
    }

    Outline OutlineOf(const Planes& picture, Box person)
    {
        Outline o{ 256, 144, false, std::vector<uint8_t>(256 * 144) };
        for (int y = 0; y < 144; ++y) for (int x = 0; x < 256; ++x)
        {
            const int px = (x * 2 + 1) * picture.width / 512, py = (y * 2 + 1) * picture.height / 288;
            if (px >= person.x0 && px < person.x1 && py >= person.y0 && py < person.y1) o.pixels[size_t(y) * 256 + x] = 255;
        }
        return o;
    }

    Planes Run(VideoEffects& effects, const Planes& in, const FrameParams& params, int width, int height)
    {
        Planes out{ width, height };
        effects.Process(in.Frame(), params, [&](const uint8_t* y, UINT yPitch, const uint8_t* uv, UINT uvPitch) {
            out.y.resize(size_t(width) * height);
            out.uv.resize(size_t(width) * height / 2);
            for (int r = 0; r < height; ++r) memcpy(&out.y[size_t(r) * width], y + size_t(r) * yPitch, width);
            for (int r = 0; r < height / 2; ++r) memcpy(&out.uv[size_t(r) * width], uv + size_t(r) * uvPitch, width);
        });
        return out;
    }

    // How much brightness changes within 32 pixels anywhere in the box, 0..1. The stripes have 1.
    double Contrast(const Planes& p, Box b)
    {
        if (p.y.empty()) return 99;
        int worst = 0;
        for (int y = b.y0; y < b.y1; y += 6) for (int x = b.x0; x + 32 <= b.x1; x += 16)
        {
            int low = 255, high = 0;
            for (int i = 0; i < 32; ++i) { low = std::min(low, p.Y(x + i, y)); high = std::max(high, p.Y(x + i, y)); }
            worst = std::max(worst, high - low);
        }
        return worst / 219.0;
    }

    void Time(GpuDevice& gpu, int width, int height)
    {
        VideoEffects effects;
        if (FAILED(effects.Initialize(&gpu, width, height))) return;
        const Box person{ width / 3, height / 4, width * 2 / 3, height };
        const Planes in = Picture(width, height, person);
        const Outline outline = OutlineOf(in, person);
        for (int blur : { 0, 50, 100 })
        {
            FrameParams params;
            params.outline = &outline;
            params.effects.blur = blur;
            std::vector<double> times;
            for (int i = 0; i < 60; ++i)
            {
                const auto start = std::chrono::steady_clock::now();
                effects.Process(in.Frame(), params, [](const uint8_t*, UINT, const uint8_t*, UINT) {});
                times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            std::sort(times.begin(), times.end());
            printf("     %d x %d, blur %d: middle %.1f ms, slowest %.1f\n", width, height, blur, times[30], times.back());
        }
    }
}

int wmain()
{
    GpuDevice gpu;
    VideoEffects effects;
    if (FAILED(gpu.Create()) || FAILED(effects.Initialize(&gpu, 1920, 1080))) { printf("SKIP (no usable graphics card)\n"); return 0; }

    const Box all{ 0, 0, 1920, 1080 }, block{ 640, 240, 1280, 1080 }, left{ 0, 0, 560, 1080 }, right{ 1360, 0, 1920, 1080 }, above{ 0, 0, 1920, 160 };
    const Planes in = Picture(1920, 1080, block);
    const Outline outline = OutlineOf(in, block);

    FrameParams plain, blurred;
    plain.outline = blurred.outline = &outline;
    const Planes off = Run(effects, in, plain, 1920, 1080);
    Expect("without blur the stripes are there", Contrast(off, left) > 0.9);
    FrameParams zero = plain;
    zero.effects.blur = 0;
    zero.outline = nullptr;
    Expect("blur 0 changes nothing", off == Run(effects, in, zero, 1920, 1080));

    blurred.effects.blur = 50;
    const Planes half = Run(effects, in, blurred, 1920, 1080);
    printf("     stripes left: %.3f, right %.3f, above %.3f; away from the picture's edges: %.3f, %.3f\n", Contrast(half, left), Contrast(half, right), Contrast(half, above),
           Contrast(half, { 96, 96, 560, 984 }), Contrast(half, { 1360, 96, 1824, 984 }));
    Expect("stripes gone away from the picture's edges", Contrast(half, { 96, 96, 560, 984 }) < 0.02 && Contrast(half, { 1360, 96, 1824, 984 }) < 0.02);
    Expect("stripes gone beside the person", Contrast(half, left) < AtEdge && Contrast(half, right) < AtEdge);
    Expect("stripes gone above the person", Contrast(half, above) < AtEdge);
    Expect("the person stays as it is", !half.y.empty() && std::abs(half.Y(960, 700) - RedY) <= 2 && std::abs(half.U(960, 700) - RedU) <= 2 && std::abs(half.V(960, 700) - RedV) <= 2);
    // Well inside the block the picture must be untouched, right up to near the edge
    Expect("the person is sharp near the edge", !half.y.empty() && std::abs(half.V(block.x0 + 24, 700) - RedV) <= 3);
    int glow = half.y.empty() ? 999 : 0;
    for (int d = 24; d <= 200 && glow < 999; d += 8) for (int y = 300; y < 1060; y += 40)
        glow = std::max({ glow, std::abs(half.V(block.x0 - d, y) - 128), std::abs(half.V(block.x1 + d, y) - 128) });
    printf("     red outside the person: %d\n", glow);
    Expect("no red glow in the room", glow < 3);
    int bright = half.y.empty() ? 999 : 0;
    for (int x = 20; x < 600; x += 4) bright = std::max(bright, std::abs(half.Y(x, 700) - 125));
    Expect("the room keeps its brightness", bright < 12);

    FrameParams nobody = blurred;
    nobody.outline = nullptr;
    Expect("no outline: everything is blurred", Contrast(Run(effects, in, nobody, 1920, 1080), { 0, 0, 1920, 1080 }) < 0.35 && Contrast(Run(effects, in, nobody, 1920, 1080), left) < AtEdge);
    const Outline empty;
    nobody.outline = &empty;
    Expect("empty outline: the same", Contrast(Run(effects, in, nobody, 1920, 1080), left) < AtEdge);

    FrameParams zoomed = blurred;
    zoomed.crop = { 0.0f, 0.3f, 0.5f, 0.5f };
    Expect("zoomed in: still no stripes", Contrast(Run(effects, in, zoomed, 1920, 1080), { 0, 0, 1180, 1080 }) < AtEdge);
    FrameParams mirrored = blurred;
    mirrored.effects.mirror = true;
    const Planes mirror = Run(effects, in, mirrored, 1920, 1080);
    Expect("mirrored: still no stripes", Contrast(mirror, left) < AtEdge && Contrast(mirror, right) < AtEdge);

    FrameParams scene = plain, both;
    scene.effects.background = background::Scene(1);
    both = scene;
    both.effects.blur = 80;
    Expect("a background wins over blur", Run(effects, in, scene, 1920, 1080) == Run(effects, in, both, 1920, 1080));

    FrameParams graded = blurred;
    graded.effects.color.contrast = 0.4f;
    graded.effects.light.direction = LightSettings::Left;
    Expect("with colours and light: no stripes", Contrast(Run(effects, in, graded, 1920, 1080), left) < 0.08);

    const Box person43{ 400, 240, 880, 960 };
    const Planes narrow = Picture(1280, 960, person43);
    const Outline outline43 = OutlineOf(narrow, person43);
    FrameParams bars = blurred;
    bars.outline = &outline43;
    const Planes four = Run(effects, narrow, bars, 1920, 1080);
    Expect("4:3 keeps its black bars", !four.y.empty() && four.Y(100, 500) == 16 && four.U(100, 500) == 128 && four.Y(1850, 500) == 16);
    Expect("4:3: no stripes", Contrast(four, { 260, 0, 660, 1080 }) < AtEdge);

    // Weak blur still has to do something, and more has to do more.
    double last = 2;
    bool falls = true;
    for (int strength : { 1, 10, 20 })
    {
        blurred.effects.blur = strength;
        const double now = Contrast(Run(effects, in, blurred, 1920, 1080), left);
        printf("     blur %d: %.3f of the stripes left\n", strength, now);
        falls = falls && now < last;
        last = now + 1e-9;
    }
    Expect("more blur leaves less", falls);

    // Switching all the time, with outlines missing: stripes only while everything is off.
    bool safe = true, shown = true;
    for (int i = 0; i < 60; ++i)
    {
        FrameParams p;
        const int mode = i / 5 % 4; // background, blur, off, blur
        if (mode == 0) p.effects.background = background::Scene(2);
        if (mode % 2) p.effects.blur = 50;
        p.outline = i % 3 ? &outline : nullptr;
        const double contrast = Contrast(Run(effects, in, p, 1920, 1080), left);
        if (mode == 2) shown = shown && contrast > 0.9;
        else safe = safe && contrast < 0.3;
    }
    Expect("switching never shows the room", safe);
    Expect("and off is really off", shown);

    // The light alone hides nothing, so it may stay for a moment when outlines are missing.
    Planes greyPerson = in; // the red can't get any brighter
    for (int y = block.y0; y < block.y1; ++y) for (int x = block.x0; x < block.x1; ++x)
    {
        greyPerson.y[size_t(y) * 1920 + x] = 90;
        greyPerson.uv[size_t(y / 2) * 1920 + x] = 128;
    }
    FrameParams light;
    light.effects.light.direction = LightSettings::Front;
    light.effects.light.strength = 1;
    light.outline = &outline;
    const int lit = Run(effects, greyPerson, light, 1920, 1080).Y(960, 700);
    light.outline = nullptr;
    bool stays = lit > 90 + 5;
    for (int i = 0; i < 15; ++i) stays = stays && Run(effects, greyPerson, light, 1920, 1080).Y(960, 700) > 90 + 5;
    Expect("light: stays for 15 pictures without an outline", stays);
    Expect("light: then goes out", std::abs(Run(effects, greyPerson, light, 1920, 1080).Y(960, 700) - 90) <= 1);

    Time(gpu, 1920, 1080);
    Time(gpu, 3840, 2160);
    printf("%s\n", g_failures ? "FAILED" : "All checks passed");
    return g_failures ? 1 : 0;
}
