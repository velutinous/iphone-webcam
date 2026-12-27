// UsbTest: checks the USB cable connection against a stand-in for Apple's USB service.
// Exit code 0 = all checks passed. Doesn't need iTunes or an iPhone.

#include "../engine/UsbMux.h"

#include <ws2tcpip.h>
#include <windows.h>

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

    std::string Message(const std::string& xml)
    {
        const uint32_t header[4] = { static_cast<uint32_t>(16 + xml.size()), 1, 8, 1 };
        return std::string(reinterpret_cast<const char*>(header), sizeof(header)) + xml;
    }

    std::string Device(int id, const char* type)
    {
        return "<dict><key>DeviceID</key><integer>" + std::to_string(id) + "</integer><key>Properties</key><dict><key>ConnectionType</key>\n"
               "\t<string>" + type + "</string><key>DeviceID</key><integer>" + std::to_string(id) + "</integer></dict></dict>";
    }

    // Answers one connection per reply; keeps what the client asked.
    struct Service
    {
        SOCKET listener = INVALID_SOCKET;
        uint16_t port = 0;
        std::vector<std::string> requests;
        std::thread thread;

        explicit Service(std::vector<std::string> replies)
        {
            listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            int length = sizeof(address);
            bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
            listen(listener, 4);
            getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
            port = ntohs(address.sin_port);
            thread = std::thread([this, replies] {
                for (const auto& reply : replies)
                {
                    SOCKET s = accept(listener, nullptr, nullptr);
                    if (s == INVALID_SOCKET) return;
                    std::string request(16, '\0');
                    recv(s, request.data(), 16, MSG_WAITALL);
                    uint32_t size = *reinterpret_cast<const uint32_t*>(request.data());
                    std::string body(size - 16, '\0');
                    recv(s, body.data(), static_cast<int>(body.size()), MSG_WAITALL);
                    requests.push_back(body);
                    // In small pieces: a reply can arrive split up.
                    for (size_t i = 0; i < reply.size(); i += 40)
                    {
                        send(s, reply.data() + i, static_cast<int>(std::min<size_t>(40, reply.size() - i)), 0);
                    }
                    shutdown(s, SD_SEND);
                    char c;
                    while (recv(s, &c, 1, 0) > 0) {}
                    closesocket(s);
                }
            });
        }
        ~Service() { closesocket(listener); thread.join(); }
    };

    const std::string Ok = "<plist><dict><key>MessageType</key><string>Result</string><key>Number</key><integer>0</integer></dict></plist>";
    const std::string Refused = "<plist><dict><key>MessageType</key><string>Result</string><key>Number</key><integer>3</integer></dict></plist>";

    std::string List(const std::string& devices)
    {
        return Message("<plist><dict><key>DeviceList</key><array>" + devices + "</array></dict></plist>");
    }
}

int main()
{
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 1;
    std::wstring reason;
    {
        // A phone known over Wi-Fi comes first; the one on the cable must be used.
        Service service({ List(Device(7, "Network") + Device(12, "USB")), Message(Ok) + "video" });
        SOCKET s = usbmux::Connect(5005, reason, service.port);
        Expect("connects", s != INVALID_SOCKET);
        char video[5] = {};
        int n = s == INVALID_SOCKET ? 0 : recv(s, video, sizeof(video), MSG_WAITALL);
        Expect("the phone's first bytes aren't lost", n == 5 && std::string(video, 5) == "video");
        if (s != INVALID_SOCKET) closesocket(s);
        Expect("uses the phone on the cable", service.requests.size() == 2 && service.requests[1].find("<key>DeviceID</key><integer>12</integer>") != std::string::npos);
        Expect("sends the port in network byte order", service.requests.size() == 2 && service.requests[1].find("<integer>36115</integer>") != std::string::npos);
    }
    {
        Service service({ List(Device(7, "Network")) });
        Expect("no phone on the cable", usbmux::Connect(5005, reason, service.port) == INVALID_SOCKET && reason.find(L"Plug it in") != std::wstring::npos);
    }
    {
        Service service({ List(Device(12, "USB")), Message(Refused) });
        Expect("app not open on the phone", usbmux::Connect(5005, reason, service.port) == INVALID_SOCKET && reason.find(L"Open Velvet") != std::wstring::npos);
    }
    {
        Service service({ std::string("\xff\xff\xff\xff garbage reply", 18) });
        Expect("a broken reply is refused", usbmux::Connect(5005, reason, service.port) == INVALID_SOCKET && reason.find(L"didn't answer") != std::wstring::npos);
    }
    Expect("iTunes not running", usbmux::Connect(5005, reason, 1) == INVALID_SOCKET && reason.find(L"Open iTunes") != std::wstring::npos);

    WSACleanup();
    printf(g_failures ? "%d check(s) failed\n" : "All checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
