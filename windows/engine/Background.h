#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// A picture shown behind the user instead of the room. Always 16:9, like the virtual camera.
struct BackgroundImage
{
    uint32_t width = 0, height = 0;
    std::vector<uint32_t> bgra; // opaque
};

namespace background
{
    // Built-in scenes are numbered 1..SceneCount. They are drawn by code, so there are no picture licences.
    inline constexpr int SceneCount = 5;
    const wchar_t* SceneName(int id); // nullptr when there's no such scene
    std::shared_ptr<const BackgroundImage> Scene(int id);

    // Reads a picture (JPEG, PNG and whatever else Windows can open) and crops its centre to 16:9.
    // Returns nullptr and a message for the user if it can't be used. Needs COM on this thread.
    std::shared_ptr<const BackgroundImage> Load(const wchar_t* path, std::wstring& error);
}
