// BackgroundTest: checks the outline format, the background pictures and the GPU step, and times it at 4K.
// With --phone it also watches the engine's picture while a FakePhone streams, and fails if the room
// (the FakePhone's pattern) is ever visible while a background or blur should hide it:
//   BackgroundTest --phone         FakePhone --jump-face [--lose-outline]
//   BackgroundTest --old-phone     FakePhone --no-outline
// Exit code 0 = all checks passed.

#include "../engine/Background.h"
#include "../engine/GpuDevice.h"
#include "../engine/VelvetEngine.h"
#include "../engine/VideoEffects.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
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

    // Writes a 24-bit BMP.
    std::wstring SavePicture(const wchar_t* name, int width, int height, const std::function<COLORREF(int, int)>& color)
    {
        wchar_t folder[MAX_PATH];
        GetTempPathW(MAX_PATH, folder);
        std::wstring path = std::wstring(folder) + name;
        int stride = (width * 3 + 3) & ~3;
        std::vector<uint8_t> pixels(size_t(stride) * height);
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x)
        {
            COLORREF c = color(x, y);
            uint8_t* p = &pixels[size_t(height - 1 - y) * stride + x * 3];
            p[0] = GetBValue(c); p[1] = GetGValue(c); p[2] = GetRValue(c);
        }
        BITMAPFILEHEADER file{};
        BITMAPINFOHEADER info{ sizeof(info), width, height, 1, 24, BI_RGB };
        file.bfType = 0x4D42;
        file.bfOffBits = sizeof(file) + sizeof(info);
        file.bfSize = file.bfOffBits + static_cast<DWORD>(pixels.size());
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD written;
        WriteFile(h, &file, sizeof(file), &written, nullptr);
        WriteFile(h, &info, sizeof(info), &written, nullptr);
        WriteFile(h, pixels.data(), static_cast<DWORD>(pixels.size()), &written, nullptr);
        CloseHandle(h);
        return path;
    }

    void TestOutline()
    {
        auto read = [](std::vector<uint8_t> data, Outline& o) { return ReadOutline(data.data(), data.size(), o); };
        Outline o;
        Expect("outline", read({ 0, 0, 4, 0, 2, 2, 0, 4, 255 }, o) && !o.blurred && o.width == 4 && o.height == 2 && o.pixels == std::vector<uint8_t>({ 0, 0, 0, 255, 255, 255, 255, 255 }));
        Expect("no outline for this frame", read({ 1, 0, 0, 0, 0 }, o) && o.blurred && o.width == 0 && o.pixels.empty());
        bool refused = true;
        for (const std::vector<uint8_t>& bad : std::vector<std::vector<uint8_t>>{ {}, { 0, 0, 4, 0 }, { 0, 0, 4, 0, 2 }, { 0, 0, 4, 0, 2, 2, 0 }, { 0, 0, 4, 0, 2, 8, 0 },
                 { 0, 0, 4, 0, 2, 7, 0, 0, 1 }, { 0, 0, 4, 0, 2, 7 }, { 0, 0, 0, 0, 2, 7, 0 }, { 0, 255, 255, 255, 255, 7, 0 }, { 0, 0, 0, 0, 0, 1, 1 } })
            refused = refused && !read(bad, o) && o.width == 0 && o.pixels.empty();
        Expect("damaged outlines are refused", refused);
    }

    void TestPictures()
    {
        bool scenes = !background::Scene(0) && !background::SceneName(0) && !background::Scene(background::SceneCount + 1) && !background::SceneName(background::SceneCount + 1);
        for (int id = 1; id <= background::SceneCount; ++id)
        {
            auto s = background::Scene(id);
            scenes = scenes && s && background::SceneName(id) && s->width * 9 == s->height * 16 && s->bgra.size() == size_t(s->width) * s->height;
        }
        Expect("built-in scenes", scenes);

        // Left and right thirds red, middle green: the crop to 16:9 keeps the centre.
        std::wstring error;
        std::wstring wide = SavePicture(L"velvet-test-wide.bmp", 3200, 600, [](int x, int) { return x < 1000 || x > 2200 ? RGB(255, 0, 0) : RGB(0, 255, 0); });
        auto image = background::Load(wide.c_str(), error);
        Expect("wide picture is cropped to its centre", image && image->width == 1066 && image->height == 600 && (image->bgra[0] & 0xFFFFFF) == 0x00FF00 && (image->bgra.back() & 0xFFFFFF) == 0x00FF00);
        std::wstring tall = SavePicture(L"velvet-test-tall.bmp", 4500, 6000, [](int, int y) { return y < 1500 || y > 4500 ? RGB(255, 0, 0) : RGB(0, 0, 255); });
        image = background::Load(tall.c_str(), error);
        Expect("large picture shrinks to 4K", image && image->width == 3840 && image->height == 2160 && (image->bgra[0] & 0xFFFFFF) == 0x0000FF);
        bool missing = !background::Load(L"does-not-exist.png", error) && error.find(L"wasn't found") != std::wstring::npos;
        HANDLE h = CreateFileW(tall.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD written;
        WriteFile(h, "not a picture", 13, &written, nullptr);
        CloseHandle(h);
        Expect("missing and broken files are refused", missing && !background::Load(tall.c_str(), error) && !error.empty());
        DeleteFileW(wide.c_str());
        DeleteFileW(tall.c_str());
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
        // Room: luma 200. Person: luma 90, the left half of the picture. Background: luma 16 (black).
        auto black = std::make_shared<BackgroundImage>();
        black->width = 32; black->height = 18;
        black->bgra.assign(32 * 18, 0xFF000000u);
        Outline half;
        half.width = 512; half.height = 288;
        half.pixels.resize(512 * 288);
        for (int i = 0; i < 512 * 288; ++i) half.pixels[i] = i % 512 < 256 ? 255 : 0;

        std::vector<uint8_t> data;
        auto frameOf = [&](int w, int h, int edge) {
            data.assign(size_t(w) * h * 3 / 2, 128);
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) data[size_t(y) * w + x] = x < edge ? 90 : 200;
            DecodedFrame f;
            f.y = data.data(); f.uv = data.data() + size_t(w) * h; f.pitch = w; f.width = w; f.height = h;
            return f;
        };
        std::vector<uint8_t> row(3840);
        auto run = [&](const DecodedFrame& f, const FrameParams& p, int width) {
            return SUCCEEDED(effects.Process(f, p, [&](const uint8_t* y, UINT yp, const uint8_t*, UINT) { memcpy(row.data(), y + size_t(500) * yp, width); }));
        };
        auto brightest = [&](int from, int to) { return *std::max_element(row.begin() + from, row.begin() + to); };

        FrameParams p;
        p.hasFaceInfo = true;
        DecodedFrame frame = frameOf(1920, 1080, 960);
        Expect("no background: nothing changes", run(frame, p, 1920) && row[100] == 90 && row[1800] == 200);
        p.effects.background = black;
        Expect("no outline: background covers everything", run(frame, p, 1920) && brightest(0, 1920) <= 17);
        Outline none;
        p.outline = &none;
        Expect("failed outline: background covers everything", run(frame, p, 1920) && brightest(0, 1920) <= 17);
        p.outline = &half;
        Expect("person kept, room replaced", run(frame, p, 1920) && row[100] == 90 && row[940] >= 88 && row[1800] <= 17);
        printf("     brightest at the edge: %d (person 90, room 200)\n", brightest(0, 1920));
        Expect("no bright rim of the room", brightest(0, 1920) <= 100);
        frame = frameOf(1920, 1080, 953); // the outline is 7 pixels too wide
        run(frame, p, 1920);
        printf("     outline 7 pixels too wide, brightest: %d\n", brightest(0, 1920));
        printf("     strip:"); for (int x = 948; x < 966; ++x) printf(" %d", row[x]); printf("\n");
        Expect("edge follows the picture", brightest(0, 1920) <= 110);
        frame = frameOf(1920, 1080, 960);
        p.effects.mirror = true;
        Expect("mirrored", run(frame, p, 1920) && row[1800] == 90 && row[100] <= 17);
        p.effects.mirror = false;
        p.crop = { 0.25f, 0.25f, 0.5f, 0.5f };
        Expect("zoomed in", run(frame, p, 1920) && row[100] == 90 && row[1800] <= 17);
        p.crop = {};
        frame = frameOf(606, 1080, 303); // upright phone: the bars at the sides show the background too
        auto white = std::make_shared<BackgroundImage>(*black);
        std::fill(white->bgra.begin(), white->bgra.end(), 0xFFFFFFFFu);
        p.effects.background = white;
        Expect("background instead of black bars", run(frame, p, 1920) && row[10] >= 234 && row[700] == 90 && row[1910] >= 234);

        // Studio light: a person in the middle, the room untouched.
        frame = frameOf(1920, 1080, 1920);
        for (int y = 0; y < 1080; ++y) for (int x = 0; x < 1920; ++x) if (x < 640 || x >= 1280) data[size_t(y) * 1920 + x] = 60;
        Outline middle = half;
        for (int i = 0; i < 512 * 288; ++i) middle.pixels[i] = i % 512 >= 171 && i % 512 < 341 ? 255 : 0;
        FrameParams l;
        l.hasFaceInfo = true;
        l.outline = &middle;
        l.effects.light.strength = 0.8f;
        auto lit = [&](int direction) { l.effects.light.direction = direction; return run(frame, l, 1920) && row[100] == 60 && row[1800] == 60; };
        Expect("no light: nothing changes", lit(0) && row[700] == 90 && row[1220] == 90);
        Expect("light from the left", lit(1) && row[700] > 110 && row[700] > row[1220] + 25);
        Expect("light from the right", lit(3) && row[1220] > 110 && row[1220] > row[700] + 25);
        Expect("light from the front", lit(2) && row[960] > 110 && std::abs(row[700] - row[1220]) <= 3);
        l.faces = { { 0.42f, 0.35f, 0.16f, 0.25f } };
        Expect("light on a face", lit(1) && row[840] > row[1080] + 25);
        l.effects.mirror = true;
        Expect("left stays left when mirrored", lit(1) && row[840] > row[1080] + 25);
        l.effects.rotate180 = true;
        Expect("and when turned too", lit(1) && row[840] > row[1080] + 25);
        l.effects.mirror = false;
        Expect("and when only turned", lit(1) && row[840] > row[1080] + 25);
        l.effects.rotate180 = false;
        lit(1);
        const int before = row[840];
        l.outline = &none;
        Expect("a missed outline doesn't blink", lit(1) && std::abs(row[840] - before) <= 2);
        for (int i = 0; i < 20; ++i) lit(1);
        Expect("but the light goes out in the end", row[840] == 90);
        l.outline = &middle;
        l.effects.background = black;
        Expect("light and background together", run(frame, l, 1920) && row[840] > 110 && row[100] <= 17);

        frame = frameOf(3840, 2160, 1920);
        p.effects.light = { LightSettings::Left, 0.8f, 0.5f };
        p.faces = { { 0.4f, 0.3f, 0.2f, 0.3f } };
        p.effects.smoothing = p.effects.redness = 0.5f;
        effects.SetOutputSize(3840, 2160);
        p.effects.background = background::Scene(3);
        p.effects.badge = true;
        p.effects.color.contrast = 0.2f;
        // A checkerboard of edges: far more edge than any person has.
        for (int i = 0; i < 512 * 288; ++i) half.pixels[i] = (i % 512 / 16 + i / 512 / 16) % 2 ? 255 : 0;
        std::vector<double> ms;
        for (int i = 0; i < 90; ++i)
        {
            auto start = std::chrono::steady_clock::now();
            effects.Process(frame, p, [](const uint8_t*, UINT, const uint8_t*, UINT) {});
            if (i >= 15) ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        std::sort(ms.begin(), ms.end());
        printf("4K frame with a background: %.1f ms (slowest %.1f)\n", ms[ms.size() / 2], ms.back());
        Expect("fast enough for 4K at 30 fps", ms[ms.size() / 2] < 33.3 / 2);
    }

    // ----- With a FakePhone ----------------------------------------------------------------------

    struct Watch
    {
        int frames = 0, covered = 0, withPerson = 0;
        double worst = 0; // largest part of a picture that looks like the room, in % of the face's size
    };

    // Looks at every preview picture for a while. The background is pure green, blurred frames are grey.
    Watch Look(int milliseconds, int64_t& last)
    {
        constexpr int W = VELVET_PREVIEW_WIDTH, H = VELVET_PREVIEW_HEIGHT;
        constexpr double Face = 0.30 * H * 0.30 * H * 0.78 * 0.785;
        static std::vector<uint8_t> bgra(size_t(W) * H * 4);
        Watch w;
        auto like = [](const uint8_t* p, int r, int g, int b, int t) { return std::abs(p[2] - r) <= t && std::abs(p[1] - g) <= t && std::abs(p[0] - b) <= t; };
        for (ULONGLONG end = GetTickCount64() + milliseconds; GetTickCount64() < end;)
        {
            int64_t id = VELVET_GetPreviewFrame(bgra.data(), W * 4, last);
            if (id == 0) { Sleep(1); continue; }
            last = id;
            int room = 0, skin = 0;
            for (int i = 0; i < W * H; ++i)
            {
                const uint8_t* p = &bgra[size_t(i) * 4];
                if (like(p, 0, 200, 0, 40) || like(p, 51, 51, 51, 25)) continue;
                if (like(p, 228, 139, 114, 45)) ++skin;
                else ++room;
            }
            ++w.frames;
            if (room == 0 && skin == 0) ++w.covered;
            if (skin > Face / 2) ++w.withPerson;
            w.worst = std::max(w.worst, room / Face * 100);
        }
        printf("     %d pictures, %d with the person, %d fully covered, room-like at most %.0f %% of the face's size\n", w.frames, w.withPerson, w.covered, w.worst);
        return w;
    }

    void TestPhone(bool old)
    {
        std::wstring green = SavePicture(L"velvet-test-green.bmp", 320, 180, [](int, int) { return RGB(0, 200, 0); });
        wchar_t error[256];
        int64_t last = 0;
        // Eyes, mouth and the soft edge are neither skin nor background, but they are part of the face.
        constexpr double Allowed = 25;

        VELVET_SetPreviewEnabled(TRUE);
        Expect("picture file", VELVET_SetBackgroundFile(green.c_str(), error, 256));
        VELVET_Connect(L"", L"127.0.0.1", 5005);
        Watch w = Look(5000, last);
        if (old)
        {
            Expect("old iPhone app: only the background", w.frames > 60 && w.covered == w.frames);
            Expect("old iPhone app is noticed", VELVET_IsOutlineMissing());
            VELVET_SetBackground(0);
            Expect("and forgotten without a background", !VELVET_IsOutlineMissing());
            DeleteFileW(green.c_str());
            return;
        }
        Expect("room hidden from the first picture on", w.frames > 60 && w.withPerson > w.frames / 2 && w.worst < Allowed);
        Expect("outlines arrive", !VELVET_IsOutlineMissing());

        VELVET_SetBackground(0);
        w = Look(1500, last);
        Expect("(this test does see the room)", w.worst > 500);

        VELVET_SetBackgroundFile(green.c_str(), error, 256);
        Look(300, last);
        Watch leaks;
        for (int i = 0; i < 4; ++i)
        {
            VELVET_SetBackgroundBlur(50 + i);
            VELVET_SetBackground(0);
            Sleep(15);
            VELVET_SetBackgroundBlur(60 + i); // the slider moves while the switch is still going on
            VELVET_SetBackground(0);
            Watch blur = Look(1200, last);
            VELVET_SetBackgroundFile(green.c_str(), error, 256);
            VELVET_SetBackgroundBlur(0);
            Watch back = Look(1200, last);
            leaks.frames += blur.frames + back.frames;
            leaks.worst = std::max({ leaks.worst, blur.worst, back.worst });
        }
        Expect("room never visible between background and blur", leaks.frames > 100 && leaks.worst < Allowed);

        VELVET_SetFormats(3840, 2160, 1920, 1080, 30);
        w = Look(4000, last);
        Expect("room hidden while the format changes", w.frames > 20 && w.worst < Allowed);
        VELVET_SetLight(1, 0.0001f, 0); // practically invisible, but outlines keep coming during blur too
        VELVET_SetBackgroundBlur(50);
        VELVET_SetBackground(0);
        w = Look(2500, last);
        Expect("room hidden on the way to blur with the light on", w.frames > 20 && w.worst < Allowed);
        VELVET_SetLight(0, 0, 0);
        DeleteFileW(green.c_str());
    }
}

int wmain(int argc, wchar_t** argv)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1)
    {
        if (FAILED(VELVET_Initialize())) { printf("FAIL VELVET_Initialize\n"); return 1; }
        TestPhone(wcscmp(argv[1], L"--old-phone") == 0);
        VELVET_Shutdown();
    }
    else
    {
        MFStartup(MF_VERSION);
        TestOutline();
        TestPictures();
        TestGpu();
        MFShutdown();
    }
    printf(g_failures ? "%d check(s) failed\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
