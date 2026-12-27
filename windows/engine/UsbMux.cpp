#include "UsbMux.h"

#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <optional>
#include <string_view>

namespace
{
    constexpr uint32_t HeaderSize = 16;
    constexpr uint32_t MaxReplySize = 1024 * 1024;

    bool SendAll(SOCKET s, const std::string& data)
    {
        size_t sent = 0;
        while (sent < data.size())
        {
            int n = send(s, data.data() + sent, static_cast<int>(data.size() - sent), 0);
            if (n <= 0) return false;
            sent += n;
        }
        return true;
    }

    bool ReadAll(SOCKET s, char* data, size_t length)
    {
        while (length > 0)
        {
            int n = recv(s, data, static_cast<int>(length), 0);
            if (n <= 0) return false;
            data += n;
            length -= n;
        }
        return true;
    }

    SOCKET OpenService(uint16_t port)
    {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return s;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        DWORD timeout = 5000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        if (connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
        {
            closesocket(s);
            return INVALID_SOCKET;
        }
        return s;
    }

    // Sends one property-list request and returns the reply's XML. Reads exactly one message, so
    // the bytes that follow a successful "Connect" (the phone's stream) stay in the socket.
    std::optional<std::string> Request(SOCKET s, const std::string& fields)
    {
        std::string xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>" + fields +
            "<key>ClientVersionString</key><string>velvet</string>"
            "<key>ProgName</key><string>velvet</string></dict></plist>";
        // Little-endian: total length, version 1, message type 8 (property list), tag.
        const uint32_t header[4] = { static_cast<uint32_t>(HeaderSize + xml.size()), 1, 8, 1 };
        std::string message(reinterpret_cast<const char*>(header), sizeof(header));
        if (!SendAll(s, message + xml)) return std::nullopt;

        uint32_t reply[4];
        if (!ReadAll(s, reinterpret_cast<char*>(reply), sizeof(reply))) return std::nullopt;
        if (reply[0] < HeaderSize || reply[0] > MaxReplySize) return std::nullopt;
        std::string body(reply[0] - HeaderSize, '\0');
        if (!ReadAll(s, body.data(), body.size())) return std::nullopt;
        return body;
    }

    // The text of the element that follows <key>name</key>, e.g. "3" for <integer>3</integer>.
    std::optional<std::string> Value(std::string_view xml, const std::string& name)
    {
        size_t pos = xml.find("<key>" + name + "</key>");
        if (pos == std::string_view::npos) return std::nullopt;
        pos = xml.find('<', pos + name.size() + 11);
        if (pos == std::string_view::npos) return std::nullopt;
        pos = xml.find('>', pos);
        if (pos == std::string_view::npos) return std::nullopt;
        size_t end = xml.find('<', pos);
        if (end == std::string_view::npos) return std::nullopt;
        return std::string(xml.substr(pos + 1, end - pos - 1));
    }

    // The ID of the first iPhone on a cable. (iTunes also lists phones it syncs with over Wi-Fi.)
    std::optional<std::string> FindUsbDevice(std::string_view xml)
    {
        const std::string_view marker = "<key>Properties</key>";
        size_t pos = xml.find(marker);
        while (pos != std::string_view::npos)
        {
            size_t next = xml.find(marker, pos + marker.size());
            std::string_view device = xml.substr(pos, next == std::string_view::npos ? next : next - pos);
            auto id = Value(device, "DeviceID");
            if (id && !id->empty() && std::all_of(id->begin(), id->end(), [](char c) { return c >= '0' && c <= '9'; }) &&
                Value(device, "ConnectionType") == "USB")
            {
                return id;
            }
            pos = next;
        }
        return std::nullopt;
    }
}

SOCKET usbmux::Connect(uint16_t phonePort, std::wstring& reason, uint16_t servicePort)
{
    SOCKET s = OpenService(servicePort);
    if (s == INVALID_SOCKET)
    {
        reason = L"Open iTunes and keep it running. Velvet needs it to use the cable.";
        return INVALID_SOCKET;
    }
    auto devices = Request(s, "<key>MessageType</key><string>ListDevices</string>");
    closesocket(s);
    if (!devices)
    {
        reason = L"iTunes didn't answer. Close it and open it again.";
        return INVALID_SOCKET;
    }
    auto id = FindUsbDevice(*devices);
    if (!id)
    {
        reason = L"No iPhone on the cable. Plug it in, unlock it and tap Trust.";
        return INVALID_SOCKET;
    }

    s = OpenService(servicePort);
    // The service expects the port number in network byte order.
    auto reply = s == INVALID_SOCKET ? std::nullopt : Request(s,
        "<key>MessageType</key><string>Connect</string><key>DeviceID</key><integer>" + *id +
        "</integer><key>PortNumber</key><integer>" + std::to_string(htons(phonePort)) + "</integer>");
    auto code = reply ? Value(*reply, "Number") : std::nullopt;
    if (code == "0") return s;

    if (s != INVALID_SOCKET) closesocket(s);
    reason = code == "3" ? L"iPhone found on the cable. Open Velvet on it." : L"Couldn't reach the iPhone over the cable. Unplug it and plug it back in.";
    return INVALID_SOCKET;
}
