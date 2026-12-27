#pragma once

#include <winsock2.h>

#include <cstdint>
#include <string>

// Reaches a TCP port on an iPhone over the USB cable, through the "usbmux" service that comes with
// Apple's iTunes (or Apple Devices) and listens on this PC only.
namespace usbmux
{
    // Address used instead of an IP to mean "the iPhone on the USB cable".
    inline constexpr wchar_t Address[] = L"usb";
    inline constexpr uint16_t ServicePort = 27015;

    // Returns a connected, blocking socket to the port on the iPhone, or INVALID_SOCKET with a
    // reason the user can act on. servicePort is only changed by tests.
    SOCKET Connect(uint16_t phonePort, std::wstring& reason, uint16_t servicePort = ServicePort);
}
