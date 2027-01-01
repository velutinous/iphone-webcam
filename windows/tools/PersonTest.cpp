// PersonTest: checks that people and faces are found in pictures on this PC, as it's done for webcams.
//   PersonTest <folder with onnxruntime.dll and person.onnx> <folder with p1.jpg...p9.jpg> [--time | --save]
// --time   times 1,000 moving pictures, 30 a second, from the full picture to the outline
// --save   writes every picture with another background, on plain green and blurred, to compare by eye
// The photos aren't part of the project. Exit code 0 = all checks passed.

#include "../engine/Background.h"
#include "../engine/FaceFinder.h"
#include "../engine/GpuDevice.h"
#include "../engine/PersonFinder.h"
#include "../engine/VideoEffects.h"

#include <windows.h>
#include <avrt.h>
#include <objidl.h>
#include <gdiplus.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace
{
    int g_failures = 0;

    void Expect(const char* name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    }

    struct Box { float x0, y0, x1, y1; }; // parts of the picture, 0..1
    struct Photo { const wchar_t* file; Box person, room; };
    // Boxes that lie well inside the person and well inside the room, marked by hand (picture cropped to 16:9).
    const Photo Photos[] = {
        { L"p1.jpg", { .32f, .30f, .46f, .65f }, { .88f, .02f, .99f, .40f } },
        { L"p2.jpg", { .44f, .20f, .58f, .90f }, { .02f, .05f, .12f, .50f } },
        { L"p3.jpg", { .48f, .45f, .60f, .95f }, { .02f, .10f, .20f, .60f } },
        { L"p6.jpg", { .48f, .35f, .60f, .60f }, { .02f, .10f, .20f, .50f } },
        { L"p7.jpg", { .36f, .30f, .54f, .95f }, { .75f, .10f, .95f, .80f } },
        { L"p8.jpg", { .45f, .76f, .51f, .95f }, { .02f, .10f, .20f, .50f } },
        { L"p9.jpg", { .24f, .32f, .38f, .60f }, { .70f, .10f, .95f, .90f } },
    };

    struct Nv12
    {
        int width = 0, height = 0;
        std::vector<uint8_t> data;
        // Part of the picture, without copying. x and y have to be even.
        DecodedFrame Frame(int x, int y, int w, int h) const
        {
            DecodedFrame f;
            f.y = data.data() + size_t(y) * width + x;
            f.uv = data.data() + size_t(width) * height + size_t(y / 2) * width + x;
            f.pitch = width;
            f.width = w;
            f.height = h;
            return f;
        }
        DecodedFrame Frame() const { return Frame(0, 0, width, height); }
    };

    Nv12 Convert(const BackgroundImage& image, int width, int height)
    {
        Nv12 out{ width, height, std::vector<uint8_t>(size_t(width) * height * 3 / 2) };
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x)
        {
            const uint32_t p = image.bgra[size_t(y) * image.height / height * image.width + size_t(x) * image.width / width];
            const float b = float(p & 255), g = float((p >> 8) & 255), r = float((p >> 16) & 255);
            const float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            out.data[size_t(y) * width + x] = uint8_t(l * 219 / 255 + 16.5f);
            if (x % 2 == 0 && y % 2 == 0)
            {
                uint8_t* uv = &out.data[size_t(width) * height + size_t(y / 2) * width + x];
                uv[0] = uint8_t(std::clamp((b - l) / 1.8556f * 224 / 255 + 128.5f, 0.0f, 255.0f));
                uv[1] = uint8_t(std::clamp((r - l) / 1.5748f * 224 / 255 + 128.5f, 0.0f, 255.0f));
            }
        }
        return out;
    }

    double Mean(const Outline& o, Box b)
    {
        double sum = 0;
        int count = 0;
        for (uint32_t y = uint32_t(b.y0 * o.height); y < uint32_t(b.y1 * o.height); ++y)
            for (uint32_t x = uint32_t(b.x0 * o.width); x < uint32_t(b.x1 * o.width); ++x, ++count) sum += o.pixels[size_t(y) * o.width + x];
        return count ? sum / count : -1;
    }

    void SavePng(const std::wstring& path, const uint8_t* y, UINT yPitch, const uint8_t* uv, UINT uvPitch, int width, int height)
    {
        Gdiplus::Bitmap bitmap(width, height, PixelFormat24bppRGB);
        Gdiplus::BitmapData lock{};
        Gdiplus::Rect all(0, 0, width, height);
        bitmap.LockBits(&all, Gdiplus::ImageLockModeWrite, PixelFormat24bppRGB, &lock);
        for (int j = 0; j < height; ++j) for (int i = 0; i < width; ++i)
        {
            const float l = (y[size_t(j) * yPitch + i] - 16) / 219.0f;
            const uint8_t* c = uv + size_t(j / 2) * uvPitch + (i & ~1);
            const float cb = (c[0] - 128) / 224.0f, cr = (c[1] - 128) / 224.0f;
            auto byte = [](float v) { return uint8_t(std::clamp(v * 255 + 0.5f, 0.0f, 255.0f)); };
            uint8_t* p = static_cast<uint8_t*>(lock.Scan0) + ptrdiff_t(j) * lock.Stride + i * 3;
            p[0] = byte(l + 1.8556f * cb);
            p[1] = byte(l - 0.187324f * cb - 0.468124f * cr);
            p[2] = byte(l + 1.5748f * cr);
        }
        bitmap.UnlockBits(&lock);
        const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
        bitmap.Save(path.c_str(), &png);
    }

    bool LoadedFrom(const std::wstring& folder)
    {
        wchar_t path[MAX_PATH]{}, full[MAX_PATH]{};
        HMODULE modules[512];
        DWORD size = 0;
        EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &size);
        GetFullPathNameW(folder.c_str(), MAX_PATH, full, nullptr);
        int found = 0;
        bool own = true;
        for (DWORD i = 0; i < size / sizeof(HMODULE); ++i)
        {
            GetModuleFileNameW(modules[i], path, MAX_PATH);
            const wchar_t* name = wcsrchr(path, L'\\');
            if (!name || _wcsicmp(name + 1, L"onnxruntime.dll") != 0) continue;
            ++found;
            own = own && _wcsnicmp(path, full, wcslen(full)) == 0;
        }
        return found == 1 && own;
    }

    void TestFaces(VideoEffects& effects, const std::vector<Nv12>& photos)
    {
        using Clock = std::chrono::steady_clock;
        auto ms = [](Clock::time_point since) { return std::chrono::duration<double, std::milli>(Clock::now() - since).count(); };
        FaceFinder faces;
        Expect("faces: wants nothing before it's started", !faces.Wants());
        auto start = Clock::now();
        const bool started = faces.Start();
        printf("     starting the face finder: %.0f ms\n", ms(start));
        Expect("faces: starts", started);
        if (!started) return;

        double slowestSubmit = 0;
        bool waits = true;
        auto find = [&](const Nv12& picture) -> std::optional<std::vector<NormRect>> {
            std::vector<uint8_t> nv12;
            if (FAILED(effects.ReadSmall(picture.Frame(), FaceFinder::Width, FaceFinder::Height, nv12))) return {};
            for (int i = 0; i < 100 && !faces.Wants(); ++i) Sleep(5);
            const auto begin = Clock::now();
            faces.Submit(std::move(nv12));
            slowestSubmit = std::max(slowestSubmit, ms(begin));
            waits = waits && !faces.Wants();
            while (ms(begin) < 3000)
            {
                if (auto result = faces.Take())
                {
                    printf("     %zu faces after %.0f ms", result->size(), ms(begin));
                    for (const NormRect& f : *result) printf(", centre %.2f %.2f, width %.2f", f.cx(), f.cy(), f.w);
                    printf("\n");
                    return result;
                }
                Sleep(1);
            }
            return {};
        };
        // Centres of the faces, marked by hand: p1, p2, p3, p6
        struct { size_t photo; float x, y; } known[] = { { 0, .39f, .48f }, { 1, .50f, .31f }, { 2, .53f, .44f }, { 3, .51f, .56f } };
        for (const auto& k : known)
        {
            auto result = find(photos[k.photo]);
            Expect("faces: one, in the right place", result && result->size() == 1 && std::abs(result->front().cx() - k.x) < 0.05f && std::abs(result->front().cy() - k.y) < 0.05f);
        }
        // Two people: the middle half of p3 beside the middle half of p6
        Nv12 both = photos[2];
        for (int y = 0; y < both.height * 3 / 2; ++y)
        {
            uint8_t* row = both.data.data() + size_t(y) * both.width;
            memcpy(row, photos[2].data.data() + size_t(y) * both.width + 480, 960);
            memcpy(row + 960, photos[3].data.data() + size_t(y) * both.width + 480, 960);
        }
        auto two = find(both);
        Expect("faces: two people", two && two->size() == 2);
        auto none = find({ 1920, 1080, std::vector<uint8_t>(size_t(1920) * 1080 * 3 / 2, 128) });
        Expect("faces: nobody in a grey picture", none && none->empty());
        Expect("faces: every result only once", !faces.Take());
        printf("     handing over a picture took at most %.2f ms\n", slowestSubmit);
        Expect("faces: handing over doesn't wait", slowestSubmit < 1 && waits);
        faces.Submit(std::vector<uint8_t>(10));
        Sleep(100);
        Expect("faces: a picture of the wrong size is ignored", !faces.Take());
    }

    void Time(PersonFinder& finder, VideoEffects& effects, const std::vector<Nv12>& photos)
    {
        using Clock = std::chrono::steady_clock;
        std::vector<double> total, shrunk;
        std::vector<uint8_t> nv12;
        Outline outline;
        DWORD task = 0;
        AvSetMmThreadCharacteristicsW(L"Capture", &task); // as the engine does for a webcam
        auto next = Clock::now();
        for (int i = 0; i < 1000; ++i)
        {
            const Nv12& photo = photos[size_t(i) / 50 % photos.size()];
            const int x = (i * 6) % (photo.width - 1920) & ~1, y = (i * 2) % (photo.height - 1080) & ~1;
            std::this_thread::sleep_until(next);
            next += std::chrono::microseconds(33333);
            const auto start = Clock::now();
            const bool read = SUCCEEDED(effects.ReadSmall(photo.Frame(x, y, 1920, 1080), PersonFinder::Width, PersonFinder::Height, nv12));
            const auto middle = Clock::now();
            if (!read || !finder.Find(nv12, outline)) { Expect("every picture works", false); return; }
            total.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            shrunk.push_back(std::chrono::duration<double, std::milli>(middle - start).count());
        }
        std::sort(total.begin(), total.end());
        std::sort(shrunk.begin(), shrunk.end());
        printf("     whole step: middle %.1f ms, 95 of 100 within %.1f, worst %.1f (small picture alone: middle %.1f)\n",
               total[500], total[950], total.back(), shrunk[500]);
        Expect("middle at most 15 ms", total[500] <= 15);
        Expect("95 of 100 within 25 ms", total[950] <= 25);
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3) { printf("Usage: PersonTest <model folder> <photo folder> [--time | --save]\n"); return 2; }
    const std::wstring folder = argv[1], pictures = std::wstring(argv[2]) + L"\\", mode = argc > 3 ? argv[3] : L"";
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ULONG_PTR gdiplus = 0;
    Gdiplus::GdiplusStartupInput startup;
    Gdiplus::GdiplusStartup(&gdiplus, &startup, nullptr);

    GpuDevice gpu;
    VideoEffects effects;
    if (FAILED(gpu.Create()) || FAILED(effects.Initialize(&gpu, 1920, 1080))) { printf("SKIP (no usable graphics card)\n"); return 0; }

    std::wstring error;
    Outline outline;
    std::vector<uint8_t> nv12;
    {
        PersonFinder other;
        Expect("a missing folder is refused with a message", !other.Start(L"C:\\missing", error) && !error.empty());
        outline.width = 5;
        Expect("without a model there is no outline", !other.Find(std::vector<uint8_t>(256 * 144 * 3 / 2, 128), outline) && outline.width == 0 && outline.pixels.empty());
    }

    PersonFinder finder;
    error.clear();
    const bool started = finder.Start(folder, error);
    Expect("starts", started);
    if (!started) wprintf(L"     %s\n", error.c_str());
    Expect("uses its own onnxruntime.dll, not the one in Windows", LoadedFrom(folder));
    Expect("a picture of the wrong size is refused", !finder.Find(std::vector<uint8_t>(100), outline) && outline.width == 0);

    const bool timing = mode == L"--time";
    std::vector<Nv12> photos;
    for (const Photo& photo : Photos)
    {
        auto image = background::Load((pictures + photo.file).c_str(), error);
        if (!image) { wprintf(L"FAIL %s: %s\n", photo.file, error.c_str()); return 1; }
        photos.push_back(timing ? Convert(*image, 2240, 1260) : Convert(*image, 1920, 1080));
        finder.Reset();
        const bool found = SUCCEEDED(effects.ReadSmall(photos.back().Frame(), PersonFinder::Width, PersonFinder::Height, nv12)) && finder.Find(nv12, outline);
        const double person = found ? Mean(outline, photo.person) : -1, room = found ? Mean(outline, photo.room) : 999;
        wprintf(L"     %s: person %.0f, room %.0f\n", photo.file, person, room);
        Expect("outline has the model's size", outline.width == PersonFinder::Width && outline.height == PersonFinder::Height && outline.pixels.size() == size_t(256) * 144);
        Expect("person found", person > 200);
        Expect("room left out", room < 20);
    }

    // Someone who walks out must not stay behind in the outline.
    finder.Reset();
    const Nv12 grey{ 1920, 1080, std::vector<uint8_t>(size_t(1920) * 1080 * 3 / 2, 128) };
    bool left = SUCCEEDED(effects.ReadSmall(photos[1].Frame(), 256, 144, nv12)) && finder.Find(nv12, outline);
    left = left && SUCCEEDED(effects.ReadSmall(grey.Frame(), 256, 144, nv12)) && finder.Find(nv12, outline);
    printf("     grey picture right after a person: %.1f\n", left ? Mean(outline, { 0, 0, 1, 1 }) : -1);
    Expect("nobody is found in a grey picture", left && Mean(outline, { 0, 0, 1, 1 }) < 20);

    // The small picture itself: left half dark, right half bright, one colour.
    Nv12 halves{ 1280, 960, std::vector<uint8_t>(size_t(1280) * 960 * 3 / 2, 90) };
    for (int y = 0; y < 960; ++y) for (int x = 0; x < 1280; ++x) halves.data[size_t(y) * 1280 + x] = x < 640 ? 40 : 200;
    const bool shrunk = SUCCEEDED(effects.ReadSmall(halves.Frame(), 256, 144, nv12)) && nv12.size() == size_t(256) * 144 * 3 / 2;
    Expect("small picture: size, sides and colour", shrunk && nv12[256 * 70 + 10] == 40 && nv12[256 * 70 + 245] == 200 && nv12[256 * 144 + 300] == 90);

    if (!timing) TestFaces(effects, photos);
    if (timing && g_failures == 0) Time(finder, effects, photos);
    if (mode == L"--save")
    {
        auto green = std::make_shared<BackgroundImage>();
        green->width = 32; green->height = 18;
        green->bgra.assign(32 * 18, 0xFF00C000u);
        for (int i = 1; i <= 9; ++i)
        {
            const std::wstring name = L"p" + std::to_wstring(i);
            auto image = background::Load((pictures + name + L".jpg").c_str(), error);
            if (!image) continue;
            const Nv12 photo = Convert(*image, 1920, 1080);
            finder.Reset();
            if (FAILED(effects.ReadSmall(photo.Frame(), 256, 144, nv12)) || !finder.Find(nv12, outline)) continue;
            FrameParams params;
            params.hasFaceInfo = true;
            params.outline = &outline;
            const wchar_t* endings[] = { L"-scene.png", L"-green.png", L"-blur20.png", L"-blur50.png", L"-blur100.png" };
            const int blurs[] = { 0, 0, 20, 50, 100 };
            for (int k = 0; k < 5; ++k)
            {
                params.effects.background = k == 0 ? background::Scene(1 + i % background::SceneCount) : k == 1 ? std::shared_ptr<const BackgroundImage>(green) : nullptr;
                params.effects.blur = blurs[k];
                effects.Process(photo.Frame(), params, [&](const uint8_t* y, UINT yp, const uint8_t* uv, UINT uvp) {
                    SavePng(pictures + L"out-" + name + endings[k], y, yp, uv, uvp, 1920, 1080);
                });
            }
        }
    }
    printf("%s\n", g_failures ? "FAILED" : "All checks passed");
    return g_failures ? 1 : 0;
}
