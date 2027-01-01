// WebcamTest: checks how a webcam and its format are chosen and what the user is told. Opens no camera.
// Exit code 0 = all checks passed.

#include "../engine/WebcamChoice.h"

#include <cstdio>

namespace
{
    int g_failures = 0;

    void Expect(const char* name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name);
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
        Expect("gone", !FindWebcam({ a, b }, { L"Third", L"usb#9" }));
        Expect("without a name only the ID counts", !FindWebcam({ { L"", L"usb#4" } }, { L"", L"usb#9" }));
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

int wmain()
{
    TestFormats();
    TestFind();
    TestMessages();
    printf("%s\n", g_failures ? "FAILED" : "All checks passed");
    return g_failures ? 1 : 0;
}
