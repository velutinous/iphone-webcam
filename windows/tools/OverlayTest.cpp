// OverlayTest: checks the picture that is laid over the camera's: colours, order, sizes, updates, bad
// arguments and the way without a graphics card, and times it at 4K.
// With --phone [port] it also watches the engine's picture while a FakePhone streams, and fails if the
// camera is ever visible under a cover:
//   OverlayTest --phone         FakePhone
// Exit code 0 = all checks passed.

#include "../engine/Background.h"
#include "../engine/FrameWriter.h"
#include "../engine/GpuDevice.h"
#include "../engine/VelvetEngine.h"
#include "../engine/VideoEffects.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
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

    using Image = std::shared_ptr<const OverlayImage>;

    Image Copy(const void* bgra, int width, int height, int stride)
    {
        OverlaySlot slot;
        return slot.Set(static_cast<const uint8_t*>(bgra), width, height, stride) ? slot.Get() : nullptr;
    }

    // Premultiplied pixel from a plain colour.
    uint32_t Pixel(int r, int g, int b, int a)
    {
        auto p = [&](int v) { return static_cast<uint32_t>((v * a + 127) / 255); };
        return (uint32_t(a) << 24) | (p(r) << 16) | (p(g) << 8) | p(b);
    }

    Image Make(int width, int height, const std::function<uint32_t(int, int)>& pixel)
    {
        std::vector<uint32_t> data(size_t(width) * height);
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) data[size_t(y) * width + x] = pixel(x, y);
        return Copy(data.data(), width, height, width * 4);
    }
    Image Solid(int width, int height, uint32_t color) { return Make(width, height, [=](int, int) { return color; }); }

    struct Yuv { double y, u, v; };

    // What a premultiplied pixel adds to the picture (BT.709 video range).
    Yuv Convert(uint32_t p)
    {
        const double b = p & 0xFF, g = (p >> 8) & 0xFF, r = (p >> 16) & 0xFF, a = (p >> 24) / 255.0;
        const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        return { y * 219 / 255 + 16 * a, (b - y) / 1.8556 * 224 / 255 + 128 * a, (r - y) / 1.5748 * 224 / 255 + 128 * a };
    }

    struct Planes
    {
        int width = 0, height = 0;
        std::vector<uint8_t> y, uv;
        bool operator==(const Planes&) const = default;
        int Y(int px, int py) const { return y[size_t(py) * width + px]; }
        int U(int px, int py) const { return uv[size_t(py / 2) * width + (px & ~1)]; }
        int V(int px, int py) const { return uv[size_t(py / 2) * width + (px & ~1) + 1]; }
        bool Is(int px, int py, uint32_t opaque, int tolerance = 1) const
        {
            const Yuv c = Convert(opaque);
            return std::abs(Y(px, py) - c.y) <= tolerance && std::abs(U(px, py) - c.u) <= tolerance && std::abs(V(px, py) - c.v) <= tolerance;
        }
        bool Uniform(uint32_t opaque) const
        {
            for (int py = 0; py < height; ++py) for (int px = 0; px < width; ++px) if (!Is(px, py, opaque)) return false;
            return true;
        }
    };

    // Largest difference between a picture and what it has to be: the overlay (of the same size) over the
    // picture without it.
    double WorstError(const Planes& plain, const Planes& out, const OverlayImage& o)
    {
        double worst = 0;
        const int w = out.width, h = out.height;
        for (int y = 0; y < h; y += 2) for (int x = 0; x < w; x += 2)
        {
            Yuv sum{};
            double alpha = 0;
            for (int i = 0; i < 4; ++i)
            {
                const int px = x + i % 2, py = y + i / 2;
                const uint32_t p = o.bgra[size_t(py) * w + px];
                const Yuv c = Convert(p);
                const double a = (p >> 24) / 255.0;
                worst = std::max(worst, std::abs(out.Y(px, py) - (plain.Y(px, py) * (1 - a) + c.y)));
                sum.u += c.u / 4; sum.v += c.v / 4; alpha += a / 4;
            }
            worst = std::max(worst, std::abs(out.U(x, y) - (plain.U(x, y) * (1 - alpha) + sum.u)));
            worst = std::max(worst, std::abs(out.V(x, y) - (plain.V(x, y) * (1 - alpha) + sum.v)));
        }
        return worst;
    }

    // A camera picture where every place looks different.
    struct Camera
    {
        std::vector<uint8_t> data;
        DecodedFrame frame;
        Camera(int w, int h) : data(size_t(w) * h * 3 / 2)
        {
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) data[size_t(y) * w + x] = static_cast<uint8_t>(16 + (x * 7 + y * 13) % 220);
            for (int y = 0; y < h / 2; ++y) for (int x = 0; x < w; ++x) data[size_t(w) * h + size_t(y) * w + x] = static_cast<uint8_t>(70 + (x * 5 + y * 3) % 110);
            frame.y = data.data(); frame.uv = data.data() + size_t(w) * h; frame.pitch = w; frame.width = w; frame.height = h;
        }
    };

    // Stripes of clear, half and opaque pixels in several colours, with single-pixel detail.
    uint32_t Mixed(int x, int y)
    {
        const uint32_t colors[] = { Pixel(255, 0, 0, 255), 0, Pixel(0, 90, 255, 128), Pixel(255, 255, 255, 255), Pixel(255, 230, 0, 40), Pixel(0, 0, 0, 200), 0 };
        if (y > 700) return colors[(x + y) % 7];
        return colors[(x / 64 + y / 48) % 7];
    }

    void TestArguments()
    {
        std::vector<uint8_t> tiny(64 * 64 * 4, 255);
        const uint8_t* p = tiny.data();
        Expect("overlay is accepted", VELVET_SetOverlay(p, 64, 64, 256) && VELVET_SetOverlay(p, 60, 64, 256) && VELVET_SetOverlay(p, 1, 1, 4));
        bool refused = true;
        const int32_t bad[][3] = { { 0, 5, 256 }, { 5, 0, 256 }, { -1, 5, 256 }, { 5, -1, 256 }, { 64, 64, 255 }, { 64, 64, 0 }, { 64, 64, -256 },
                                   { 3841, 1, 20000 }, { 1, 2161, 256 }, { INT32_MAX, 1, INT32_MAX }, { 1, INT32_MAX, 4 }, { 0x40000000, 1, 0 },
                                   { 0x40000001, 1, 4 }, { INT32_MIN, INT32_MIN, INT32_MIN } };
        for (auto& b : bad) refused = refused && !VELVET_SetOverlay(p, b[0], b[1], b[2]);
        Expect("bad arguments are refused", refused);
        Expect("null or 0x0 clears", VELVET_SetOverlay(nullptr, 0, 0, 0) && VELVET_SetOverlay(nullptr, 64, -3, 1) && VELVET_SetOverlay(p, 0, 0, 0));

        // The memory ends right after the last pixel, although the rows are further apart.
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        const size_t page = info.dwPageSize;
        auto memory = static_cast<uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE, PAGE_NOACCESS));
        VirtualAlloc(memory, page, MEM_COMMIT, PAGE_READWRITE);
        const size_t used = 100 * 7 + 40;
        uint8_t* rows = memory + page - used;
        for (int y = 0; y < 8; ++y) memset(rows + y * 100, y + 1, 40);
        Image image = Copy(rows, 10, 8, 100);
        bool copied = image != nullptr;
        for (int i = 0; copied && i < 80; ++i) copied = image->bgra[i] == 0x01010101u * (i / 10 + 1);
        Expect("rows with gaps, nothing read past the end", copied && VELVET_SetOverlay(rows, 10, 8, 100));
        VELVET_SetOverlay(nullptr, 0, 0, 0);
        VirtualFree(memory, 0, MEM_RELEASE);

        std::atomic<bool> ok = true;
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) threads.emplace_back([&, t] {
            for (int i = 0; i < 2000; ++i) ok = ok & (VELVET_SetOverlay(i % 5 ? p : nullptr, 1 + (i + t) % 64, 64, 256) != FALSE);
        });
        for (auto& t : threads) t.join();
        VELVET_SetOverlay(nullptr, 0, 0, 0);
        Expect("many threads at once", ok);
    }

    // The way without a graphics card. Its result is only visible in the small preview.
    void TestFallback()
    {
        constexpr int W = VELVET_PREVIEW_WIDTH, H = VELVET_PREVIEW_HEIGHT;
        FrameWriter writer;
        writer.SetOutputSize(1920, 1080);
        writer.SetPreviewEnabled(true);
        Camera camera(1920, 1080);
        std::vector<uint8_t> plain(size_t(W) * H * 4), out(plain.size());
        int64_t id = 0;
        auto draw = [&](const DecodedFrame& frame, const OverlayImage* overlay, std::vector<uint8_t>& to) {
            writer.Write(frame, overlay);
            const int64_t now = writer.CopyPreview(to.data(), W * 4, id);
            if (now) id = now;
            return now != 0;
        };
        auto is = [&](int x, int y, int r, int g, int b) {
            const uint8_t* p = &out[(size_t(y) * W + x) * 4];
            return std::abs(p[2] - r) <= 4 && std::abs(p[1] - g) <= 4 && std::abs(p[0] - b) <= 4;
        };
        Image clear = Solid(1920, 1080, 0), white = Solid(1920, 1080, Pixel(255, 255, 255, 255));
        Expect("no graphics card: clear changes nothing", draw(camera.frame, nullptr, plain) && draw(camera.frame, clear.get(), out) && plain == out);

        std::fill(camera.data.begin(), camera.data.begin() + 1920 * 1080, uint8_t(16)); // black
        std::fill(camera.data.begin() + 1920 * 1080, camera.data.end(), uint8_t(128));
        Image marks = Make(1920, 1080, [](int x, int y) {
            if (x < 960 && y < 540) return Pixel(255, 0, 0, 255);
            if (x >= 960 && y < 540) return Pixel(0, 0, 255, 128);
            return x < 960 ? Pixel(0, 200, 0, 255) : 0;
        });
        auto right = [&] { return is(100, 100, 255, 0, 0) && is(900, 100, 0, 0, 128) && is(100, 500, 0, 200, 0) && is(900, 500, 0, 0, 0); };
        Expect("no graphics card: colours", draw(camera.frame, marks.get(), out) && right());
        writer.SetTransform(true, true);
        Expect("no graphics card: not mirrored or turned", draw(camera.frame, marks.get(), out) && right());
        writer.SetTransform(false, false);
        Camera upright(606, 1080);
        Expect("no graphics card: covers black bars", draw(upright.frame, white.get(), out) && std::all_of(out.begin(), out.end(), [](uint8_t v) { return v >= 253; }));
        bool sizes = true;
        for (auto [w, h] : { std::pair{ 1, 1 }, { 3, 2 }, { 640, 360 }, { 1919, 1079 }, { 3840, 2160 } })
        {
            Image left = Make(w, h, [w](int x, int) { return x < (w + 1) / 2 ? Pixel(255, 255, 255, 255) : Pixel(255, 0, 0, 255); });
            sizes = sizes && draw(camera.frame, left.get(), out) && is(3, 3, 255, 255, 255) && (w == 1 ? is(956, 536, 255, 255, 255) : is(956, 536, 255, 0, 0));
        }
        Expect("no graphics card: other sizes are stretched", sizes);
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
        int outW = 1920, outH = 1080;
        HRESULT last = S_OK;
        auto run = [&](const DecodedFrame& f, const FrameParams& p) {
            Planes out;
            last = effects.Process(f, p, [&](const uint8_t* y, UINT yp, const uint8_t* uv, UINT uvp) {
                out.width = outW; out.height = outH;
                out.y.resize(size_t(outW) * outH);
                out.uv.resize(size_t(outW) * outH / 2);
                for (int r = 0; r < outH; ++r) memcpy(&out.y[size_t(r) * outW], y + size_t(r) * yp, outW);
                for (int r = 0; r < outH / 2; ++r) memcpy(&out.uv[size_t(r) * outW], uv + size_t(r) * uvp, outW);
            });
            return out;
        };
        // Compares a picture with and without the overlay, everywhere.
        auto check = [&](const char* name, const DecodedFrame& f, FrameParams p, const Image& overlay) {
            p.effects.overlay = nullptr;
            const Planes plain = run(f, p);
            p.effects.overlay = overlay;
            const Planes out = run(f, p);
            const double worst = SUCCEEDED(last) && plain.width && out.width ? WorstError(plain, out, *overlay) : 999;
            printf("     largest error %.2f\n", worst);
            Expect(name, worst <= 1.6); // both pictures are rounded
        };

        Camera camera(1920, 1080);
        Planes source{ 1920, 1080, { camera.data.begin(), camera.data.begin() + 1920 * 1080 }, { camera.data.begin() + 1920 * 1080, camera.data.end() } };
        FrameParams p;
        p.hasFaceInfo = true;
        Expect("no overlay: exactly the camera's picture", run(camera.frame, p) == source);
        p.effects.overlay = Solid(1920, 1080, 0);
        Expect("clear overlay: exactly the camera's picture", run(camera.frame, p) == source);

        const uint32_t red = Pixel(255, 0, 0, 255), blue = Pixel(0, 0, 255, 255), white = Pixel(255, 255, 255, 255);
        const Image mixed = Make(1920, 1080, Mixed);
        bool solid = true;
        for (uint32_t c : { red, blue, white, Pixel(0, 0, 0, 255), Pixel(0x7B, 0x23, 0x40, 255) })
        {
            p.effects.overlay = Solid(1920, 1080, c);
            solid = solid && run(camera.frame, p).Uniform(c);
        }
        Expect("opaque colours", solid);
        check("half opaque", camera.frame, p, Solid(1920, 1080, Pixel(0, 200, 90, 128)));
        check("opaque, half and clear pixels", camera.frame, p, mixed);

        // Only the top left corner is red: it has to stay there.
        const Image corner = Make(1920, 1080, [=](int x, int y) { return x < 200 && y < 100 ? red : 0; });
        bool stays = true;
        for (int i = 0; i < 8; ++i)
        {
            FrameParams q = p;
            q.effects.mirror = i & 1;
            q.effects.rotate180 = i & 2;
            if (i & 4) q.crop = { 0.3f, 0.2f, 0.4f, 0.4f };
            q.effects.overlay = nullptr;
            const Planes plain = run(camera.frame, q);
            q.effects.overlay = corner;
            const Planes out = run(camera.frame, q);
            stays = stays && out.Is(2, 2, red) && out.Is(197, 97, red) && WorstError(plain, out, *corner) <= 1.6;
        }
        Expect("not mirrored, turned or zoomed with the picture", stays);

        Camera upright(606, 1080);
        check("over black bars", upright.frame, p, mixed);
        p.effects.overlay = Solid(1920, 1080, white);
        Expect("a cover hides black bars and picture", run(upright.frame, p).Uniform(white));

        // The right end of the badge is its dark background, almost opaque.
        p.effects.badge = true;
        Planes badge = run(camera.frame, p);
        const int bx = 1920 - 42 - 12, by = 1080 - 42 - 54;
        Expect("badge on top of the overlay", badge.Y(bx, by) < 50 && std::abs(badge.U(bx, by) - 128) < 8 && badge.Is(bx, by - 100, white) && badge.Is(100, 100, white));
        p.effects.badge = false;

        Outline person;
        person.width = 512; person.height = 288;
        person.pixels.resize(512 * 288);
        for (int i = 0; i < 512 * 288; ++i) person.pixels[i] = i % 512 >= 171 && i % 512 < 341 ? 255 : 0;
        FrameParams all = p;
        all.outline = &person;
        all.faces = { { 0.42f, 0.35f, 0.16f, 0.25f } };
        all.effects.background = background::Scene(2);
        all.effects.light = { LightSettings::Left, 0.8f, 0.5f };
        all.effects.lut = colorlut::BuiltIn(3);
        all.effects.color.contrast = 0.3f;
        all.effects.color.vignette = 0.7f;
        all.effects.redness = all.effects.smoothing = 0.5f;
        all.effects.mirror = true;
        check("with background, light, filter and retouching", camera.frame, all, mixed);
        all.effects.overlay = Solid(1920, 1080, red);
        Expect("filters don't change a cover's colour", run(camera.frame, all).Uniform(red));

        bool stretched = true;
        for (auto [w, h] : { std::pair{ 1, 1 }, { 2, 2 }, { 640, 360 }, { 1279, 719 }, { 1920, 1079 }, { 3840, 2160 } })
        {
            p.effects.overlay = Make(w, h, [=](int x, int) { return w == 1 || x < w / 2 ? red : blue; });
            const Planes out = run(camera.frame, p);
            stretched = stretched && out.Is(0, 0, red) && out.Is(200, 1079, red) && (w == 1 ? out.Uniform(red) : out.Is(1919, 0, blue) && out.Is(1700, 1079, blue));
        }
        Expect("other sizes are stretched to the whole picture", stretched);

        bool replaced = true;
        for (int i = 0; i < 12; ++i)
        {
            const uint32_t c = Pixel(i * 20, 255 - i * 20, i * 9, 255);
            p.effects.overlay = i % 6 == 5 ? nullptr : Solid(1920, 1080, c);
            const Planes out = run(camera.frame, p);
            replaced = replaced && (i % 6 == 5 ? out == source : out.Uniform(c));
        }
        Expect("replacing and clearing take effect at once", replaced);

        // Larger than any texture can be, so the upload fails.
        auto huge = std::make_shared<OverlayImage>();
        huge->width = 100000; huge->height = 1;
        p.effects.overlay = huge;
        run(camera.frame, p);
        Expect("failed upload without an older overlay is reported", FAILED(last));
        p.effects.overlay = Solid(1920, 1080, blue);
        run(camera.frame, p);
        p.effects.overlay = huge;
        run(camera.frame, p);
        const bool reported = FAILED(last);
        run(camera.frame, p);
        const bool again = FAILED(last);
        p.effects.overlay = Solid(1920, 1080, red);
        Expect("failed upload never shows the older overlay, the next one works", reported && again && run(camera.frame, p).Uniform(red));
        p.effects.overlay = huge;
        run(camera.frame, p);
        p.effects.overlay = nullptr;
        Expect("clearing after a failed upload", run(camera.frame, p) == source);

        // Two pictures take turns. The one a frame still uses must never be written to.
        {
            OverlaySlot slot;
            const std::vector<uint32_t> a(64, red), b(64, blue);
            auto set = [&](const std::vector<uint32_t>& v) { slot.Set(reinterpret_cast<const uint8_t*>(v.data()), 8, 8, 32); return slot.Get(); };
            Image held = set(a);
            const uint64_t id = held->id;
            bool ok = true;
            for (int i = 0; i < 6; ++i) ok = ok && set(i % 2 ? a : b) != held && held->bgra[63] == red && held->id == id;
            held = nullptr;
            const uint32_t* first = set(a)->bgra.get();
            const uint32_t* second = set(b)->bgra.get();
            ok = ok && first != second && set(a)->bgra.get() == first && slot.Get()->bgra[0] == red && set(b)->bgra.get() == second;
            Expect("memory is used again, but never while a frame needs it", ok && slot.Set(nullptr, 0, 0, 0) && !slot.Get());
        }

        // Only changed rows go to the graphics card. That must look the same as sending everything, also when a
        // frame misses a change, nothing changed, or the first or last row did.
        {
            OverlaySlot slot;
            std::vector<uint32_t> pixels(1920 * 1080, 0);
            const auto set = [&] { slot.Set(reinterpret_cast<const uint8_t*>(pixels.data()), 1920, 1080, 1920 * 4); };
            const std::pair<int, int> changed[] = { { 100, 180 }, { 0, 2 }, { 1078, 1080 }, { 500, 502 }, { 500, 500 }, { 0, 1080 }, { 300, 420 } };
            std::vector<std::pair<Image, Planes>> partly;
            for (int i = 0; i < 28; ++i)
            {
                const auto [from, to] = changed[i % 7];
                std::fill(pixels.begin() + from * 1920, pixels.begin() + to * 1920, Pixel(i * 9, 255 - i * 9, i * 5, i % 3 ? 255 : 120));
                set();
                if (i % 5 == 3) continue; // this one is never drawn
                p.effects.overlay = slot.Get();
                Planes out = run(camera.frame, p);
                partly.emplace_back(Copy(pixels.data(), 1920, 1080, 1920 * 4), std::move(out));
            }
            bool exact = true;
            for (const auto& [all_, out] : partly)
            {
                p.effects.overlay = all_;
                exact = exact && run(camera.frame, p) == out;
            }
            const Image now = slot.Get();
            set();
            Expect("sending only the changed rows gives the same picture", exact && slot.Get() == now);
        }

        // Another thread changes the overlay all the time, the way the engine does it.
        {
            OverlaySlot slot;
            std::atomic<bool> stop = false;
            std::atomic<int> changes = 0;
            std::thread writer([&] {
                const std::vector<uint32_t> big(1920 * 1080, red), other(1920 * 1080, white), tiny(1280 * 720, blue);
                for (int i = 0; !stop; ++i, ++changes)
                {
                    if (i % 100 == 0) slot.Set(nullptr, 0, 0, 0);
                    else if (i % 40 < 10) slot.Set(reinterpret_cast<const uint8_t*>(tiny.data()), 1280, 720, 1280 * 4);
                    else slot.Set(reinterpret_cast<const uint8_t*>((i % 2 ? big : other).data()), 1920, 1080, 1920 * 4);
                }
            });
            bool whole = true;
            for (int i = 0; i < 60; ++i)
            {
                p.effects.overlay = slot.Get();
                const Planes out = run(camera.frame, p);
                whole = whole && (!p.effects.overlay ? out == source : out.Uniform(p.effects.overlay->bgra[0]));
            }
            stop = true;
            writer.join();
            printf("     %d changes during 60 frames\n", changes.load());
            Expect("changes from another thread never show half a picture", whole);
        }

        // 4K with everything on.
        effects.SetOutputSize(3840, 2160);
        outW = 3840; outH = 2160;
        Camera large(3840, 2160);
        for (int i = 0; i < 512 * 288; ++i) person.pixels[i] = (i % 512 / 16 + i / 512 / 16) % 2 ? 255 : 0; // edges everywhere
        all.effects.badge = true;
        all.effects.background = background::Scene(3);
        const Image see = Solid(3840, 2160, Pixel(40, 90, 200, 128)); // hides nothing, so nothing can be skipped
        std::vector<double> copies;
        OverlaySlot slot;
        std::vector<uint32_t> next(see->bgra.get(), see->bgra.get() + 3840 * 2160);
        // rows: how much of the overlay changes; every: in every how many frames.
        auto time = [&](const char* name, bool overlay, int rows, int every) {
            std::vector<double> ms;
            double sum = 0;
            all.effects.overlay = overlay ? see : nullptr;
            for (int i = 0; i < 75; ++i)
            {
                auto start = std::chrono::steady_clock::now();
                auto elapsed = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
                if (rows > 0 && i % every == 0)
                {
                    std::fill_n(next.begin(), size_t(3840) * rows, Pixel(40 + i, 90, 200, 128));
                    start = std::chrono::steady_clock::now();
                    all.effects.overlay = nullptr; // the frame before is done
                    slot.Set(reinterpret_cast<const uint8_t*>(next.data()), 3840, 2160, 3840 * 4);
                    copies.push_back(elapsed()); // in the app this is another thread's time
                    all.effects.overlay = slot.Get();
                    start = std::chrono::steady_clock::now();
                }
                last = effects.Process(large.frame, all, [](const uint8_t*, UINT, const uint8_t*, UINT) {});
                if (i >= 15) { ms.push_back(elapsed()); sum += ms.back(); }
            }
            std::sort(ms.begin(), ms.end());
            printf("4K frame, everything on, %s: %.1f ms (average %.1f, slowest %.1f)\n", name, ms[ms.size() / 2], sum / ms.size(), ms.back());
            return SUCCEEDED(last) ? every > 1 ? sum / ms.size() : ms[ms.size() / 2] : 999.0;
        };
        time("no overlay", false, 0, 1);
        const double still = time("overlay stays the same", true, 0, 1), clock = time("a line of text changes in every frame", true, 200, 1);
        const double moving = time("all of the overlay changes 15 times a second", true, 2160, 2); // Velvet's limit for GIFs
        std::sort(copies.begin(), copies.end());
        printf("copying a 4K overlay for the engine: %.1f ms\n", copies[copies.size() / 2]);
        Expect("fast enough for 4K at 30 fps", still < 33 && clock < 33 && moving < 33);
    }

    // ----- With a FakePhone ----------------------------------------------------------------------

    void TestPhone(uint16_t port)
    {
        constexpr int W = VELVET_PREVIEW_WIDTH, H = VELVET_PREVIEW_HEIGHT;
        std::vector<uint8_t> bgra(size_t(W) * H * 4);
        int64_t last = 0;
        struct Seen { int frames = 0, covered = 0; };
        // Counts pictures that are nothing but one of the two cover colours.
        auto look = [&](int milliseconds) {
            Seen s;
            for (ULONGLONG end = GetTickCount64() + milliseconds; GetTickCount64() < end;)
            {
                const int64_t id = VELVET_GetPreviewFrame(bgra.data(), W * 4, last);
                if (id == 0) { Sleep(1); continue; }
                last = id;
                auto all = [&](int r, int g, int b) {
                    for (size_t i = 0; i < bgra.size(); i += 4)
                        if (std::abs(bgra[i] - b) > 5 || std::abs(bgra[i + 1] - g) > 5 || std::abs(bgra[i + 2] - r) > 5) return false;
                    return true;
                };
                ++s.frames;
                if (all(200, 0, 100) || all(0, 160, 40)) ++s.covered;
            }
            printf("     %d pictures, %d covered\n", s.frames, s.covered);
            return s;
        };
        const std::vector<uint32_t> one(3840 * 2160, Pixel(200, 0, 100, 255)), two(3840 * 2160, Pixel(0, 160, 40, 255));
        auto cover = [&](const std::vector<uint32_t>& c, int w, int h) { return VELVET_SetOverlay(reinterpret_cast<const uint8_t*>(c.data()), w, h, w * 4) != FALSE; };

        VELVET_SetPreviewEnabled(TRUE);
        Expect("cover is accepted before the iPhone connects", cover(one, 1920, 1080));
        VELVET_Connect(L"", L"127.0.0.1", port);
        Seen s = look(4000);
        Expect("covered from the first picture on", s.frames > 60 && s.covered == s.frames);
        VELVET_SetOverlay(nullptr, 0, 0, 0);
        look(200);
        s = look(1000);
        Expect("(this test does see the camera)", s.frames > 15 && s.covered == 0);

        cover(one, 1920, 1080);
        look(200);
        std::atomic<bool> stop = false;
        std::vector<std::thread> threads;
        for (int t = 0; t < 2; ++t) threads.emplace_back([&, t] {
            for (int i = 0; !stop; ++i) cover((i + t) % 2 ? one : two, i % 3 ? 1920 : 1280, i % 3 ? 1080 : 720);
        });
        s = look(2500);
        Expect("covered while two threads change the cover", s.frames > 40 && s.covered == s.frames);
        VELVET_SetFormats(3840, 2160, 3840, 2160, 30);
        s = look(4000);
        Expect("covered while the format changes to 4K", s.frames > 20 && s.covered == s.frames);
        stop = true;
        for (auto& t : threads) t.join();
        cover(two, 3840, 2160);
        VELVET_SetTransform(TRUE, TRUE);
        VELVET_SetFormats(1280, 720, 1280, 720, 30);
        s = look(3000);
        Expect("and with a 4K cover on 720p", s.frames > 20 && s.covered == s.frames);
        VELVET_SetOverlay(nullptr, 0, 0, 0);
    }
}

int wmain(int argc, wchar_t** argv)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1)
    {
        if (FAILED(VELVET_Initialize())) { printf("FAIL VELVET_Initialize\n"); return 1; }
        TestPhone(static_cast<uint16_t>(argc > 2 ? _wtoi(argv[2]) : 5005));
        VELVET_Shutdown();
    }
    else
    {
        MFStartup(MF_VERSION);
        TestArguments();
        TestFallback();
        TestGpu();
        MFShutdown();
    }
    printf(g_failures ? "%d check(s) failed\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
