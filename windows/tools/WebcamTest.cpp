// WebcamTest: checks how a webcam is chosen, opened and read, and what the user is told. Uses a fake webcam;
// never opens a real one.
// Exit code 0 = all checks passed.

#include "../engine/Engine.h"
#include "../engine/FaceFinder.h"
#include "../engine/SlowWatch.h"
#include "FakeWebcam.h"

#include <chrono>
#include <cstdio>
#include <future>
#include <string>

namespace
{
    int g_failures = 0;
    bool g_card = false;  // there's a usable graphics card
    int g_noFaces = -1;   // what the engine says when nobody is there: 0, or -1 if this PC can't look for faces

    void Expect(const std::string& name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name.c_str());
    }

    void TestFormats()
    {
        constexpr bool Raw = false, Mjpeg = true;
        constexpr vcam::CameraFormat Hd30{ 1920, 1080, 30 }, Hd60{ 1920, 1080, 60 }, Uhd{ 3840, 2160, 30 }, Small{ 1280, 720, 30 };
        // expected: position in the list, -1 = none
        auto check = [](const char* name, std::vector<WebcamFormat> formats, vcam::CameraFormat wanted, int expected) {
            auto chosen = ChooseWebcamFormat(formats, wanted);
            Expect(name, expected < 0 ? !chosen : chosen && *chosen == size_t(expected));
        };
        check("large enough beats smaller", { { 1280, 720, 30, Raw }, { 1920, 1080, 30, Raw } }, Hd30, 1);
        check("smallest that's large enough", { { 3840, 2160, 30, Raw }, { 1920, 1080, 30, Raw }, { 2560, 1440, 30, Raw } }, Hd30, 1);
        check("fluent beats uncompressed", { { 1920, 1080, 5, Raw }, { 1920, 1080, 30, Mjpeg } }, Hd30, 1);
        check("fluent beats large", { { 1920, 1080, 5, Raw }, { 1280, 720, 30, Raw } }, Hd30, 1);
        check("size before speed", { { 1920, 1080, 30, Raw }, { 1280, 720, 60, Raw } }, Hd60, 0);
        check("not faster than needed", { { 1920, 1080, 60, Raw }, { 1920, 1080, 30, Raw } }, Hd30, 1);
        check("as fast as needed", { { 1920, 1080, 30, Raw }, { 1920, 1080, 60, Raw } }, Hd60, 1);
        check("16:9 beats 4:3", { { 1600, 1200, 30, Raw }, { 1280, 720, 30, Raw } }, Hd30, 1);
        check("but not when it's tiny", { { 1280, 960, 30, Raw }, { 640, 360, 30, Raw } }, Hd30, 0);
        check("1080p for 4K", { { 1280, 720, 30, Raw }, { 1920, 1080, 30, Raw } }, Uhd, 1);
        check("720p for 720p", { { 1920, 1080, 30, Raw }, { 1280, 720, 30, Raw } }, Small, 1);
        check("29.97 counts as 30", { { 1920, 1080, 30, Mjpeg }, { 1920, 1080, 29.97, Raw } }, Hd30, 1);
        check("uncompressed when all else is equal", { { 1920, 1080, 30, Mjpeg }, { 1920, 1080, 30, Raw } }, Hd30, 1);
        check("the only one, however bad", { { 640, 480, 15, Raw } }, Hd30, 0);
        check("upright ones aren't 16:9", { { 1080, 1920, 30, Raw }, { 1280, 720, 30, Raw } }, Hd30, 1);
        check("nonsense is skipped", { { 0, 0, 30, Raw }, { 1920, 1080, 0, Raw }, { 640, 480, 30, Raw } }, Hd30, 2);
        check("no formats", {}, Hd30, -1);
    }

    void TestFind()
    {
        const Webcam a{ L"HD Cam", L"usb#1" }, b{ L"HD Cam", L"usb#2" }, c{ L"Other", L"usb#3" };
        Expect("found by its ID", FindWebcam({ a, b, c }, b) == b);
        Expect("the ID counts, not the name", FindWebcam({ a, c }, { L"Old name", L"usb#3" }) == c);
        Expect("IDs are compared without case", FindWebcam({ c }, { L"x", L"USB#3" }) == c);
        Expect("other port: found by its name", FindWebcam({ a, c }, { L"HD Cam", L"usb#9" }) == a);
        Expect("two with that name: no guess", !FindWebcam({ a, b }, { L"HD Cam", L"usb#9" }));
        Expect("had a twin: only the ID counts", !FindWebcam({ b }, a, true) && FindWebcam({ a, b }, a, true) == a);
        Expect("gone", !FindWebcam({ a, b }, { L"Third", L"usb#9" }));
        Expect("without a name only the ID counts", !FindWebcam({ { L"", L"usb#4" } }, { L"", L"usb#9" }));
    }

    void TestLeftOut()
    {
        Expect("Velvet's own camera is recognised", IsOwnCamera({ L"Velvet", L"\\\\?\\swd#vcamdevapi#abc#{e5323777-f976-4f5b-9b55-b94699c46e44}\\global" }));
        Expect("with Windows' addition to the name, too", IsOwnCamera({ L"Velvet, Windows Virtual Camera", L"\\\\?\\SWD#VCAMDEVAPI#abc" }));
        Expect("a USB camera called Velvet stays", !IsOwnCamera({ L"Velvet Cam", L"\\\\?\\usb#vid_1234" }));
        Expect("other virtual cameras stay", !IsOwnCamera({ L"OBS Virtual Camera", L"\\\\?\\swd#vcamdevapi#def" }));
        Expect("the same device in two groups", IsSameDevice(L"\\\\?\\acpi#cam#1#{aaaa}\\global", L"\\\\?\\ACPI#cam#1#{bbbb}\\global"));
        Expect("normal and infrared camera in one device", !IsSameDevice(L"\\\\?\\display#cam#1#{aaaa}\\{normal}", L"\\\\?\\display#cam#1#{bbbb}\\{infrared}"));
        Expect("two devices", !IsSameDevice(L"\\\\?\\acpi#cam#1#{aaaa}\\global", L"\\\\?\\acpi#cam#2#{aaaa}\\global"));
    }

    constexpr vcam::CameraFormat Hd{ 1920, 1080, 30 };

    // Worst difference from the colours the fake webcam should show, in the middle of each quarter
    double ColorError(const FakeCamera& camera, const DecodedFrame& f)
    {
        double worst = 0;
        for (UINT32 i = 0; i < 4; ++i)
        {
            const UINT32 x = (i % 2 ? 3 : 1) * f.width / 4 / 2 * 2, y = (i / 2 ? 3 : 1) * f.height / 4 / 2 * 2;
            const auto want = FakeYuv(camera.colors[i], true, false);
            const uint8_t* uv = f.uv + size_t(y / 2) * f.pitch + x;
            worst = std::max({ worst, std::abs(f.y[size_t(y) * f.pitch + x] - want[0]), std::abs(uv[0] - want[1]), std::abs(uv[1] - want[2]) });
        }
        return worst;
    }

    double Ms(std::chrono::steady_clock::time_point since) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count(); }

    void TestReader(GpuDevice* gpu, const std::string& where)
    {
        auto expect = [&](const char* name, bool ok) { Expect(where + ": " + name, ok); };
        auto camera = std::make_shared<FakeCamera>();
        camera->modes = { { MFVideoFormat_NV12, 1280, 720, 30 }, { MFVideoFormat_NV12, 1920, 1080, 30 } };
        WebcamDevices devices{ [] { return std::vector<Webcam>{}; }, [camera](const std::wstring&, IMFMediaSource** s) { return OpenFakeWebcam(camera, s); } };
        {
            WebcamReader reader(devices);
            expect("opens", SUCCEEDED(reader.Open(L"x", Hd, gpu)));
            int good = 0;
            double worst = 999;
            bool onCard = false;
            for (int i = 0; i < 10; ++i)
            {
                HRESULT hr = reader.Next(2000, [&](const DecodedFrame& f) {
                    if (f.width == 1920 && f.height == 1080) ++good;
                    onCard = f.texture != nullptr;
                    if (f.texture) reader.ReadBack(f, [&](const DecodedFrame& cpu) { worst = ColorError(*camera, cpu); });
                    else worst = ColorError(*camera, f);
                });
                if (FAILED(hr)) break;
            }
            expect("ten pictures in the right size", good == 10);
            expect("used the right format", camera->mode == 1);
            printf("     colour error %.1f, %s\n", worst, onCard ? "on the graphics card" : "in normal memory");
            expect("the colours are right", worst <= 2);

            Sleep(500);
            LONGLONG age = MAXLONGLONG;
            reader.Next(2000, [&](const DecodedFrame& f) { age = MFGetSystemTime() - f.timestamp; });
            printf("     picture after a pause: %.0f ms old\n", age == MAXLONGLONG ? -1.0 : age / 10000.0);
            expect("after a pause: the newest picture", age < 100 * 10000LL);

            expect("the same format still fits", !reader.WouldChange(Hd));
            expect("another format would fit better", reader.WouldChange({ 1280, 720, 30 }));

            camera->hanging = true;
            while (SUCCEEDED(reader.Next(200, [](const DecodedFrame&) {}))) {}
            auto start = std::chrono::steady_clock::now();
            HRESULT hr = reader.Next(300, [](const DecodedFrame&) {});
            expect("hanging: gives up in time", hr == HRESULT_FROM_WIN32(ERROR_TIMEOUT) && Ms(start) < 600);

            auto canceller = std::async(std::launch::async, [&] { Sleep(200); start = std::chrono::steady_clock::now(); reader.Cancel(); });
            hr = reader.Next(5000, [](const DecodedFrame&) {});
            const double took = Ms(start);
            canceller.wait();
            expect("hanging: Cancel works at once", hr == E_ABORT && took < 200);
            expect("and stays", reader.Next(2000, [](const DecodedFrame&) {}) == E_ABORT);
            expect("the light is on", camera->light);
            reader.Close();
            expect("the light is off after Close", !camera->light);
            camera->hanging = false;
        }
        {
            WebcamReader reader(devices);
            reader.Open(L"x", Hd, gpu);
            reader.Next(2000, [](const DecodedFrame&) {});
            camera->unplugged = true;
            HRESULT hr = S_OK;
            auto start = std::chrono::steady_clock::now();
            while (SUCCEEDED(hr) && Ms(start) < 3000) hr = reader.Next(2000, [](const DecodedFrame&) {});
            expect("unplugged: says so", hr == MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED);
            camera->unplugged = false;
        }
        struct { const char* name; FakeMode mode; } colours[] = {
            { "YUY2", { MFVideoFormat_YUY2, 1280, 720, 30 } },
            { "YUY2 with the colours of old TVs", { MFVideoFormat_YUY2, 1280, 720, 30, MFVideoTransferMatrix_BT601, MFNominalRange_16_235 } },
            { "YUY2, full range", { MFVideoFormat_YUY2, 1280, 720, 30, MFVideoTransferMatrix_BT601, MFNominalRange_0_255 } },
            { "NV12, full range", { MFVideoFormat_NV12, 1280, 720, 30, MFVideoTransferMatrix_BT601, MFNominalRange_0_255 } },
            { "NV12 that doesn't say", { MFVideoFormat_NV12, 1280, 720, 30, 0, 0 } },
            { "MJPEG", { MFVideoFormat_MJPG, 1280, 720, 30, MFVideoTransferMatrix_BT601, MFNominalRange_0_255 } },
            { "MJPEG that doesn't say", { MFVideoFormat_MJPG, 1280, 720, 30, 0, 0 } },
            { "MJPEG that claims to be HD", { MFVideoFormat_MJPG, 1280, 720, 30 } },
            { "small MJPEG", { MFVideoFormat_MJPG, 640, 360, 30, 0, 0 } },
        };
        VideoEffects effects;
        if (gpu) expect("effects start", SUCCEEDED(effects.Initialize(gpu, 1280, 720)));
        for (const auto& c : colours)
        {
            auto other = std::make_shared<FakeCamera>();
            other->modes = { c.mode };
            WebcamReader reader({ devices.list, [other](const std::wstring&, IMFMediaSource** s) { return OpenFakeWebcam(other, s); } });
            double worst = 999, withEffects = gpu ? 999 : 0, shrunk = gpu ? 999 : 0;
            reader.Open(L"x", Hd, gpu);
            reader.Next(2000, [&](const DecodedFrame& f) {
                if (gpu)
                {
                    auto error = [&](const uint8_t* y, UINT pitch, const uint8_t* uv, UINT w, UINT h) {
                        DecodedFrame out;
                        out.y = y;
                        out.uv = uv;
                        out.pitch = static_cast<LONG>(pitch);
                        out.width = w;
                        out.height = h;
                        return ColorError(*other, out);
                    };
                    effects.Process(f, {}, [&](const uint8_t* y, UINT pitch, const uint8_t* uv, UINT) { withEffects = error(y, pitch, uv, 1280, 720); });
                    std::vector<uint8_t> nv12;
                    if (SUCCEEDED(effects.ReadSmall(f, 256, 144, nv12))) shrunk = error(nv12.data(), 256, nv12.data() + 256 * 144, 256, 144);
                }
                if (f.texture) reader.ReadBack(f, [&](const DecodedFrame& cpu) { worst = ColorError(*other, cpu); });
                else worst = ColorError(*other, f);
            });
            printf("     colour error %.1f, after the effects %.1f, shrunk %.1f\n", worst, withEffects, shrunk);
            expect((std::string("right colours from ") + c.name).c_str(), worst <= 3 && withEffects <= 3 && shrunk <= 3);
        }
    }

    void TestSlowOpening()
    {
        auto camera = std::make_shared<FakeCamera>();
        camera->modes = { { MFVideoFormat_NV12, 1280, 720, 30 } };
        auto shutDown = std::make_shared<std::atomic<bool>>(false);
        WebcamReader reader({ [] { return std::vector<Webcam>{}; }, [camera, shutDown](const std::wstring&, IMFMediaSource** s) {
            Sleep(1500);
            HRESULT hr = OpenFakeWebcam(camera, s);
            // Once it's abandoned, somebody has to shut it down.
            if (SUCCEEDED(hr)) std::thread([source = Microsoft::WRL::ComPtr<IMFMediaSource>(*s), shutDown] {
                Sleep(500);
                Microsoft::WRL::ComPtr<IMFPresentationDescriptor> p;
                *shutDown = source->CreatePresentationDescriptor(&p) == MF_E_SHUTDOWN;
            }).detach();
            return hr;
        } });
        auto start = std::chrono::steady_clock::now();
        auto canceller = std::async(std::launch::async, [&] { Sleep(300); reader.Cancel(); });
        HRESULT hr = reader.Open(L"x", Hd, nullptr);
        Expect("slow to open: Cancel doesn't wait for it", hr == E_ABORT && Ms(start) < 700);
        canceller.wait();
        Sleep(2200);
        Expect("and it's closed once it answers", *shutDown);
    }

    bool Until(int ms, const std::function<bool()>& done)
    {
        for (auto start = std::chrono::steady_clock::now(); Ms(start) < ms; Sleep(10))
            if (done()) return true;
        return done();
    }

    // The whole engine with a fake webcam
    void TestEngine()
    {
        struct World
        {
            std::mutex lock;
            std::vector<Webcam> present;
            std::shared_ptr<FakeCamera> camera = std::make_shared<FakeCamera>(), other = std::make_shared<FakeCamera>();
            std::atomic<HRESULT> refuse{ S_OK };
            std::atomic<int> delay{ 0 };
        };
        auto world = std::make_shared<World>();
        const Webcam cam{ L"Test Cam", L"usb#1" }, moved{ L"Test Cam", L"usb#7" }, second{ L"Second", L"usb#2" };
        auto plug = [&](std::vector<Webcam> present) {
            std::lock_guard lock(world->lock);
            world->present = std::move(present);
        };
        plug({ cam, second });
        world->camera->modes = { { MFVideoFormat_NV12, 1280, 720, 30 }, { MFVideoFormat_MJPG, 1920, 1080, 30, 0, 0 } };
        world->other->modes = { { MFVideoFormat_YUY2, 640, 480, 30, 0, 0 } };

        Engine engine({ {
            [world] { std::lock_guard lock(world->lock); return world->present; },
            [world](const std::wstring& id, IMFMediaSource** source) {
                const bool isOther = id == L"usb#2";
                if (!isOther) Sleep(world->delay);
                if (!isOther && FAILED(world->refuse)) return world->refuse.load();
                return OpenFakeWebcam(isOther ? world->other : world->camera, source);
            } }, L"", g_card });
        Expect("engine starts", SUCCEEDED(engine.Initialize()));
        engine.SetPreviewEnabled(true);
        auto status = [&] { VELVET_STATUS s{}; engine.GetStatus(&s); return s; };
        auto streaming = [&] { return status().state == VELVET_STATE_STREAMING; };
        auto says = [&](const wchar_t* text) { return wcsstr(status().message, text) != nullptr; };

        Expect("engine: lists the webcams", Until(1000, [&] { return engine.Webcams().size() == 2; }));
        Expect("engine: listing opens none", world->camera->opened == 0 && world->other->opened == 0);
        Expect("engine: none connected", !engine.ConnectedWebcam());

        engine.ConnectWebcam(cam);
        Expect("engine: streams", Until(4000, streaming));
        Expect("engine: says which one", engine.ConnectedWebcam() == cam);
        Sleep(2300);
        VELVET_STATUS s = status();
        printf("     %d x %d, %d fps, \"%ls\", \"%ls\"\n", s.width, s.height, s.fps, s.decoder, s.message);
        Expect("engine: the best format, fluent", s.width == 1920 && s.height == 1080 && s.fps >= 28);
        Expect("engine: the status names a webcam", s.source == 1 && !wcscmp(s.address, L"webcam") && !wcscmp(s.deviceName, L"Test Cam") && !wcscmp(s.decoder, L"Webcam") && s.bitrateKbps == 0);
        std::vector<uint8_t> preview(size_t(VELVET_PREVIEW_WIDTH) * VELVET_PREVIEW_HEIGHT * 4);
        int worst = engine.GetPreview(preview.data(), VELVET_PREVIEW_WIDTH * 4, 0) ? 0 : 999;
        for (size_t i = 0; i < 4; ++i)
        {
            const uint8_t* p = &preview[(size_t(VELVET_PREVIEW_HEIGHT) * (i / 2 ? 3 : 1) / 4 * VELVET_PREVIEW_WIDTH + size_t(VELVET_PREVIEW_WIDTH) * (i % 2 ? 3 : 1) / 4) * 4];
            for (size_t c = 0; c < 3; ++c) worst = std::max(worst, std::abs(p[2 - c] - world->camera->colors[i][c]));
        }
        printf("     colours in the preview: off by %d\n", worst);
        Expect("engine: the preview has the right colours", worst <= 6);
        Expect("engine: looks for faces", s.faces == g_noFaces);
        Expect("engine: a webcam can't focus on a point", !engine.FocusAt(0.5f, 0.5f));

        engine.SetFormats({ 1280, 720, 30 }, { 1280, 720, 30 });
        bool interrupted = false;
        Expect("engine: another format reopens it", Until(3000, [&] { interrupted |= !streaming(); return world->camera->mode == 0 && status().width == 1280; }) && streaming());
        Expect("engine: closes it first, so it isn't refused", !interrupted);
        engine.SetFormats(Hd, Hd);
        Expect("engine: and back", Until(3000, [&] { return world->camera->mode == 1 && status().width == 1920; }));

        world->camera->unplugged = true;
        plug({ second });
        Expect("engine: unplugged", Until(1500, [&] { return says(L"Test Cam isn't plugged in."); }) && status().state == VELVET_STATE_RECONNECTING);
        Expect("engine: then none is connected", !engine.ConnectedWebcam());
        world->camera->unplugged = false;
        plug({ second, moved });
        Expect("engine: comes back in another port", Until(4000, streaming) && engine.ConnectedWebcam() == moved);

        world->camera->hanging = true;
        Expect("engine: hanging", Until(7000, [&] { return says(L"Test Cam stopped sending a picture."); }));
        world->camera->hanging = false;
        Expect("engine: goes on by itself", Until(4000, streaming));
        world->camera->hanging = true;
        Sleep(200);
        engine.Disconnect();
        Expect("engine: disconnecting while it hangs turns the light off", Until(1000, [&] { return !world->camera->light; }) && status().state == VELVET_STATE_IDLE);
        world->camera->hanging = false;

        world->refuse = MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED;
        engine.ConnectWebcam(moved);
        Expect("engine: used by another app", Until(1500, [&] { return says(L"is being used by another app"); }));
        world->refuse = S_OK;
        world->delay = 3000;
        engine.ConnectWebcam(moved);
        Sleep(300);
        engine.ConnectWebcam(second);
        Expect("engine: another webcam while the first is slow to open", Until(1500, [&] { return streaming() && status().width == 640; }));
        Sleep(3000);
        Expect("engine: the slow one is closed again", !world->camera->light && streaming());
        world->delay = 0;

        engine.SetAutoReconnect(false);
        world->other->unplugged = true;
        Expect("engine: without reconnecting it stays off", Until(1500, [&] { return status().state == VELVET_STATE_IDLE && says(L"Second isn't plugged in."); }));
        world->other->unplugged = false;
        engine.ConnectWebcam(second);
        Until(3000, [&] { return engine.ConnectedWebcam() == second; });
        engine.ConnectWebcam(moved); // the app saves what's reported, so this mustn't be the one from before
        Expect("engine: choosing another webcam forgets the first at once", engine.ConnectedWebcam() != second);
        engine.ConnectWebcam(second);
        Until(3000, [&] { return engine.ConnectedWebcam() == second; });
        auto start = std::chrono::steady_clock::now();
        engine.Shutdown();
        printf("     shutting down took %.0f ms\n", Ms(start));
        Expect("engine: shuts down with the light off", !world->other->light && Ms(start) < 2000);
    }

    // Two webcams with the same name: the right one or none, never the other one.
    void TestTwins()
    {
        struct World
        {
            std::mutex lock;
            std::vector<Webcam> present;
            std::shared_ptr<FakeCamera> first = std::make_shared<FakeCamera>(), twin = std::make_shared<FakeCamera>();
        };
        auto world = std::make_shared<World>();
        const Webcam a{ L"HD Cam", L"usb#1" }, b{ L"HD Cam", L"usb#2" };
        world->first->modes = world->twin->modes = { { MFVideoFormat_NV12, 1280, 720, 30 } };
        auto plug = [&](std::vector<Webcam> present) {
            std::lock_guard lock(world->lock);
            world->first->unplugged = std::find(present.begin(), present.end(), a) == present.end();
            world->present = std::move(present);
        };
        Engine engine({ {
            [world] { std::lock_guard lock(world->lock); return world->present; },
            [world](const std::wstring& id, IMFMediaSource** source) { return OpenFakeWebcam(id == L"usb#2" ? world->twin : world->first, source); } }, L"", g_card });
        engine.Initialize();
        auto status = [&] { VELVET_STATUS s{}; engine.GetStatus(&s); return s; };
        auto streaming = [&] { return status().state == VELVET_STATE_STREAMING; };

        plug({ b });
        engine.ConnectWebcam(a, true);
        Sleep(2500);
        Expect("twins: at the start, the other one isn't used", world->twin->opened == 0 && wcsstr(status().message, L"isn't plugged in"));
        plug({ a, b });
        Expect("twins: the right one is, once it's there", Until(4000, streaming) && engine.ConnectedWebcam() == a);
        plug({ b });
        Sleep(4500);
        Expect("twins: after unplugging, the other one isn't used", world->twin->opened == 0 && !engine.ConnectedWebcam());

        plug({ a });
        engine.ConnectWebcam(a);
        Expect("twins: alone at first", Until(4000, streaming));
        plug({ a, b });
        Sleep(2500);
        plug({ b });
        Sleep(4500);
        Expect("twins: one that came later isn't used either", world->twin->opened == 0 && !engine.ConnectedWebcam());
        engine.Shutdown();
    }

    void TestSlow()
    {
        auto run = [](double fps, double seconds, bool hiding) {
            SlowWatch watch;
            bool slow = false;
            for (double t = 0; t < seconds - 0.05; t += 0.1) slow = watch.Update(0.1, fps, hiding);
            return slow;
        };
        Expect("too slow: not before 10 seconds", !run(19, 9.8, true));
        Expect("too slow: after 10 seconds", run(19, 10.2, true));
        Expect("too slow: 20 is enough", !run(20, 30, true));
        Expect("too slow: only if the effect is to blame", !run(10, 30, false));
        SlowWatch watch;
        for (int i = 0; i < 9; ++i) watch.Update(1, 15, true);
        watch.Update(1, 25, true);
        Expect("too slow: a good second starts it again", !watch.Update(1, 15, true));
        for (int i = 0; i < 10; ++i) watch.Update(1, 15, true);
        Expect("too slow: and goes away when it's fluent", !watch.Update(1, 28, true));
    }

    // Stripes in the newest preview: 0 = none, 1 = all there. -1: no newer preview.
    double Stripes(Engine& engine, int64_t& last)
    {
        static std::vector<uint8_t> preview(size_t(VELVET_PREVIEW_WIDTH) * VELVET_PREVIEW_HEIGHT * 4);
        const int64_t id = engine.GetPreview(preview.data(), VELVET_PREVIEW_WIDTH * 4, last);
        if (id == 0) return -1;
        last = id;
        int worst = 0;
        for (int y = 20; y < VELVET_PREVIEW_HEIGHT; y += 60) for (int x = 16; x + 16 < VELVET_PREVIEW_WIDTH; x += 16)
        {
            int low = 255, high = 0;
            for (int i = 0; i < 16; ++i)
            {
                const int g = preview[(size_t(y) * VELVET_PREVIEW_WIDTH + x + i) * 4 + 1];
                low = std::min(low, g);
                high = std::max(high, g);
            }
            worst = std::max(worst, high - low);
        }
        return worst / 255.0;
    }

    // The fake room has nobody in it, so with a background or blur nothing of it may ever be seen.
    void TestHiding(const std::wstring& modelFolder, bool modelThere, bool effects, const std::string& where)
    {
        auto expect = [&](const char* name, bool ok) { Expect(where + ": " + name, ok); };
        auto camera = std::make_shared<FakeCamera>();
        camera->modes = { { MFVideoFormat_YUY2, 1920, 1080, 30 } };
        camera->stripes = true;
        const Webcam cam{ L"Test Cam", L"usb#1" };
        Engine engine({ { [cam] { return std::vector<Webcam>{ cam }; }, [camera](const std::wstring&, IMFMediaSource** s) { return OpenFakeWebcam(camera, s); } },
                        modelFolder, effects });
        engine.Initialize();
        engine.SetPreviewEnabled(true);
        engine.ConnectWebcam(cam);
        int64_t last = 0;
        double now = -1;
        // The most stripes seen in this time
        auto watch = [&](int ms) {
            double most = -1;
            for (auto start = std::chrono::steady_clock::now(); Ms(start) < ms; Sleep(2)) most = std::max(most, Stripes(engine, last));
            return most;
        };
        expect("the room is there at first", Until(4000, [&] { now = std::max(now, Stripes(engine, last)); return now > 0.6; }));
        expect("nothing is missing yet", !engine.IsOutlineMissing());

        engine.SetBackgroundBlur(60);
        watch(120); // the picture that was on its way
        double most = watch(1200);
        printf("     stripes left with blur: %.2f\n", most);
        expect("blur hides it from the first picture on", most >= 0 && most < 0.1);
        expect("says whether people can be found", engine.IsOutlineMissing() == (effects && !modelThere));
        const int faces = [&] { VELVET_STATUS s{}; engine.GetStatus(&s); return s.faces; }();
        expect("faces", faces == (effects ? g_noFaces : -1));

        // The order the app uses: the new one on before the old one off
        bool hidden = true;
        for (int i = 0; i < 6; ++i)
        {
            if (i % 2 == 0)
            {
                engine.SetBackground(background::Scene(1));
                engine.SetBackgroundBlur(0);
            }
            else
            {
                engine.SetBackgroundBlur(60);
                engine.SetBackground(nullptr);
            }
            const double seen = watch(250);
            // The scene has soft edges of its own, but no stripes.
            if (seen > 0.35) { hidden = false; printf("     step %d: %.2f\n", i, seen); }
        }
        expect("switching between background and blur never shows it", hidden);
        engine.SetBackgroundBlur(0);
        engine.SetBackground(nullptr);
        expect("off shows it again", watch(700) > 0.6);
        expect("and nothing is missing any more", !engine.IsOutlineMissing());

        engine.SetBackgroundBlur(60);
        watch(120);
        camera->unplugged = true;
        Sleep(200);
        camera->unplugged = false;
        expect("hidden from the first picture after a reconnect", watch(3500) < 0.1);
        engine.Shutdown();
    }

    // 1080p at 30 pictures a second, first with blur, then with everything on.
    void TestSpeed(const std::wstring& modelFolder)
    {
        auto camera = std::make_shared<FakeCamera>();
        camera->modes = { { MFVideoFormat_YUY2, 1920, 1080, 30 } };
        const Webcam cam{ L"Test Cam", L"usb#1" };
        Engine engine({ { [cam] { return std::vector<Webcam>{ cam }; }, [camera](const std::wstring&, IMFMediaSource** s) { return OpenFakeWebcam(camera, s); } }, modelFolder });
        engine.Initialize();
        engine.SetPreviewEnabled(true);
        engine.SetBackgroundBlur(50);
        engine.ConnectWebcam(cam);
        auto slowest = [&] {
            Sleep(3000);
            int fps = 999;
            for (int i = 0; i < 12; ++i, Sleep(1000)) { VELVET_STATUS s{}; engine.GetStatus(&s); fps = std::min(fps, s.fps); }
            return fps;
        };
        const int blur = slowest();
        engine.SetBackground(background::Scene(1));
        engine.SetLight({ LightSettings::Left, 0.6f, 0.2f });
        engine.SetRetouch(0.5f, 0.5f);
        ColorSettings color;
        color.contrast = color.saturation = color.vignette = 0.2f;
        engine.SetColor(color);
        const int all = slowest();
        printf("     slowest second: %d pictures with blur, %d with everything\n", blur, all);
        Expect("at least 28 pictures a second with blur", blur >= 28);
        Expect("and with everything on", all >= 28);
        Expect("not called too slow", !engine.IsEffectTooSlow() && !engine.IsOutlineMissing());
        engine.Shutdown();
    }

    void TestMessages()
    {
        auto is = [](HRESULT error, const wchar_t* text) { return WebcamMessage(error, L"HD Cam") == text; };
        Expect("unplugged", is(MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED, L"HD Cam isn't plugged in.") && is(HRESULT_FROM_WIN32(ERROR_NOT_FOUND), L"HD Cam isn't plugged in."));
        const wchar_t* used = L"HD Cam is being used by another app. Close that app, or turn its camera off.";
        Expect("used by another app", is(MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED, used) && is(MF_E_HW_MFT_FAILED_START_STREAMING, used));
        Expect("blocked by Windows", is(E_ACCESSDENIED, L"Windows doesn't let apps use the camera. Turn it on in Settings, Privacy & security, Camera."));
        Expect("no picture", is(HRESULT_FROM_WIN32(ERROR_TIMEOUT), L"HD Cam stopped sending a picture."));
        Expect("no usable format", is(MF_E_INVALIDMEDIATYPE, L"Velvet can't use the picture from HD Cam."));
        Expect("anything else", is(E_FAIL, L"Couldn't open HD Cam (0x80004005)."));
    }
}

// WebcamTest [rules | reader | engine | hiding | all] [<model folder>]: only that part; without it, all.
// speed [<model folder>]: measures 1080p with effects; not part of "all", as it says something about the PC too.
// --no-card at the end: behave as on a PC without a usable graphics card.
int wmain(int argc, wchar_t** argv)
{
    auto wanted = [&](const wchar_t* part) { return argc < 2 || !wcscmp(argv[1], L"all") || !wcscmp(argv[1], part); };
    if (wanted(L"rules"))
    {
        TestFormats();
        TestFind();
        TestMessages();
        TestLeftOut();
        TestSlow();
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);
    GpuDevice gpu;
    g_card = wcscmp(argv[argc - 1], L"--no-card") != 0 && SUCCEEDED(gpu.Create());
    if (!g_card) printf("     no graphics card: those checks are left out\n");
    if (g_card && FaceFinder().Start()) g_noFaces = 0;
    if (wanted(L"reader"))
    {
        if (g_card) TestReader(&gpu, "graphics card");
        TestReader(nullptr, "processor");
        TestSlowOpening();
    }
    if (wanted(L"engine")) { TestEngine(); TestTwins(); }
    if (wanted(L"hiding"))
    {
        const std::wstring folder = argc > 2 ? argv[2] : L"person";
        if (g_card)
        {
            TestHiding(folder, true, true, "person finder");
            TestHiding(L"missing", false, true, "no person finder");
        }
        TestHiding(folder, true, false, "no effects");
    }
    if (argc > 1 && !wcscmp(argv[1], L"speed") && g_card) TestSpeed(argc > 2 ? argv[2] : L"person");
    printf("%s\n", g_failures ? "FAILED" : "All checks passed");
    return g_failures ? 1 : 0;
}
