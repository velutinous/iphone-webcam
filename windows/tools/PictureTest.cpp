// PictureTest: checks the format and picture settings commands the engine sends, against a local TCP server.
// Exit code 0 = all checks passed. Doesn't register the virtual camera.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <vector>

#include "../engine/VelvetEngine.h"

namespace
{
    int g_failures = 0;

    using Bytes = std::vector<uint8_t>;

    void Expect(const char* name, const Bytes& actual, const Bytes& expected)
    {
        bool ok = actual == expected;
        if (!ok) ++g_failures;
        printf("%s %s:", ok ? "PASS" : "FAIL", name);
        for (uint8_t b : actual) printf(" %02X", b);
        printf("\n");
    }

    void Check(const char* name, bool ok)
    {
        if (!ok) ++g_failures;
        printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    }

    Bytes Read(SOCKET s, size_t count)
    {
        Bytes data;
        while (data.size() < count)
        {
            char b;
            if (recv(s, &b, 1, 0) != 1) break; // timeout or closed: the comparison fails
            data.push_back(static_cast<uint8_t>(b));
        }
        return data;
    }

    SOCKET Accept(SOCKET listener)
    {
        SOCKET s = accept(listener, nullptr, nullptr);
        DWORD timeout = 3000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        return s;
    }
}

int main()
{
    if (FAILED(VELVET_Initialize())) { printf("FAIL VELVET_Initialize\n"); return 1; }

    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(address);
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(listener, 1) != 0 ||
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
    {
        printf("FAIL listen\n");
        return 1;
    }

    VELVET_Connect(L"", L"127.0.0.1", ntohs(address.sin_port));
    SOCKET phone = Accept(listener);
    Expect("default format", Read(phone, 6), { 'F', 0x07, 0x80, 0x04, 0x38, 30 });
    Expect("defaults on connect", Read(phone, 7), { 'Q', 0x80, 0xB2, 0x80, 0x80, 0x80, 0x80 });

    Expect("blur off on connect", Read(phone, 2), { 'B', 0x80 });
    Expect("automatic focus on connect", Read(phone, 2), { 'D', 0x80 });
    Expect("no outline on connect", Read(phone, 2), { 'M', 0x80 });
    Expect("microphone off on connect", Read(phone, 2), { 'A', 0x80 });

    // The iPhone must not record unless there is a VB-CABLE to play into, so this depends on the PC.
    VELVET_MIC mic{};
    VELVET_GetMicrophone(&mic);
    Check("microphone is off", mic.state == VELVET_MIC_OFF);
    VELVET_SetMicrophone(TRUE, FALSE);
    Sleep(1500);
    VELVET_GetMicrophone(&mic);
    if (mic.state == VELVET_MIC_NO_CABLE) printf("SKIP asking for the microphone: VB-CABLE isn't installed\n");
    else
    {
        Expect("asks for the microphone", Read(phone, 2), { 'A', 0x81 });
        const uint8_t denied[5] = { 0, 0, 0, 1, 4 };
        send(phone, reinterpret_cast<const char*>(denied), sizeof(denied), 0);
        Sleep(200);
        VELVET_GetMicrophone(&mic);
        Check("not allowed on the iPhone", mic.state == VELVET_MIC_NOT_ALLOWED);
        const uint8_t loud[7] = { 0, 0, 0, 3, 4, 0xFF, 0x7F };
        send(phone, reinterpret_cast<const char*>(loud), sizeof(loud), 0);
        Sleep(200);
        VELVET_GetMicrophone(&mic);
        Check("sound arrives", mic.state == VELVET_MIC_ON && mic.level > 0.99f);
    }
    const bool asked = mic.state != VELVET_MIC_NO_CABLE;
    VELVET_SetMicrophone(FALSE, FALSE); // without a cable nothing was sent, or the next check fails
    if (asked) Expect("microphone off again", Read(phone, 2), { 'A', 0x80 });

    VELVET_PICTURE picture{ 2, 75, 1, 100, 1, 2 };
    VELVET_SetPicture(&picture);
    const Bytes custom{ 'Q', 0x82, 0xCB, 0x81, 0xE5, 0x81, 0x82 };
    Expect("change while streaming", Read(phone, 7), custom);

    VELVET_PICTURE wild{ 9, -5, 7, 500, -1, 40 };
    VELVET_SetPicture(&wild);
    Expect("out of range is clamped", Read(phone, 7), { 'Q', 0x82, 0x80, 0x81, 0xE5, 0x81, 0x82 });

    // Older iPhone apps skip unknown bytes one by one, so the payload must never contain a command.
    bool safe = true;
    for (int v = -1; v <= 100; ++v)
    {
        VELVET_PICTURE p{ v % 3, v, v & 1, v, v & 1, v % 3 };
        VELVET_SetPicture(&p);
        Bytes b = Read(phone, 7);
        if (b.size() != 7 || b[0] != 'Q') { safe = false; break; }
        for (size_t i = 1; i < b.size(); ++i) safe = safe && b[i] >= 0x80;
    }
    if (!safe) ++g_failures;
    printf("%s payload is safe for older iPhone apps\n", safe ? "PASS" : "FAIL");

    VELVET_SetOutputFormat(1920, 1080, 60);
    Expect("one size for both", Read(phone, 6), { 'F', 0x07, 0x80, 0x04, 0x38, 60 });
    const Bytes capture4K{ 'F', 0x0F, 0x00, 0x08, 0x70, 30 };
    VELVET_SetFormats(3840, 2160, 1920, 1080, 30);
    Expect("4K capture, 1080p camera", Read(phone, 6), capture4K);
    bool rejected = VELVET_SetFormats(3840, 2160, 1920, 1080, 60) == E_INVALIDARG; // the iPhone has no 4K60
    if (!rejected) ++g_failures;
    printf("%s unsupported capture format is rejected\n", rejected ? "PASS" : "FAIL");

    VELVET_SetBackgroundBlur(60);
    Expect("blur", Read(phone, 2), { 'B', 0xBC });
    VELVET_SetBackgroundBlur(500);
    Expect("blur is clamped", Read(phone, 2), { 'B', 0xE4 });

    VELVET_SetFocus(0);
    Expect("focus near", Read(phone, 2), { 'D', 0x81 });
    VELVET_SetFocus(-7);
    Expect("focus automatic again", Read(phone, 2), { 'D', 0x80 });
    VELVET_SetFocus(500);
    Expect("focus far is clamped", Read(phone, 2), { 'D', 0xE5 });
    VELVET_FocusAt(0.25f, 0.75f);
    Expect("focus on a point", Read(phone, 3), { 'T', 0x80 + 25, 0x80 + 75 });
    VELVET_SetTransform(TRUE, FALSE);
    VELVET_FocusAt(0.25f, 0.75f);
    Expect("point in a mirrored picture", Read(phone, 3), { 'T', 0x80 + 75, 0x80 + 75 });
    VELVET_SetTransform(FALSE, FALSE);
    VELVET_SetTransform(FALSE, TRUE);
    VELVET_FocusAt(0.25f, 0.75f);
    Expect("point in a rotated picture", Read(phone, 3), { 'T', 0x80 + 75, 0x80 + 25 });
    VELVET_SetTransform(FALSE, FALSE);
    VELVET_FocusAt(-3.0f, 9.0f);
    Expect("point outside is clamped", Read(phone, 3), { 'T', 0x80, 0x80 + 100 });

    VELVET_SetBackground(1);
    Expect("background asks for the outline", Read(phone, 2), { 'M', 0x81 });
    VELVET_SetBackground(2); // must not ask again: the next command is the picture

    VELVET_SetPicture(&picture);
    Expect("another background sends nothing", Read(phone, 7), custom);
    closesocket(phone);
    phone = Accept(listener); // the engine reconnects after about 2 seconds
    Expect("4K capture on reconnect", Read(phone, 6), capture4K);
    Expect("sent again on reconnect", Read(phone, 7), custom);
    Expect("blur on reconnect", Read(phone, 2), { 'B', 0xE4 });
    Expect("focus on reconnect", Read(phone, 2), { 'D', 0xE5 });
    Expect("outline on reconnect", Read(phone, 2), { 'M', 0x81 });
    Expect("microphone on reconnect", Read(phone, 2), { 'A', 0x80 });
    VELVET_SetLight(1, 0.6f, 0); // must not ask again, and must keep the outline when the background goes
    VELVET_SetBackground(0);
    VELVET_SetPicture(&picture);
    Expect("light keeps the outline", Read(phone, 7), custom);
    VELVET_SetLight(3, 0.9f, 1);
    VELVET_SetLight(0, 0.6f, 0);
    Expect("light off stops the outline", Read(phone, 2), { 'M', 0x80 });
    VELVET_SetLight(2, 0.6f, 0);
    Expect("light asks for the outline", Read(phone, 2), { 'M', 0x81 });
    VELVET_SetLight(2, 0, 0);
    Expect("no strength is no light", Read(phone, 2), { 'M', 0x80 });

    VELVET_Shutdown();
    printf(g_failures ? "%d check(s) failed\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
