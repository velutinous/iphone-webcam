#include "Background.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <random>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr uint32_t SceneWidth = 1920, SceneHeight = 1080;
    constexpr uint32_t MaxWidth = 3840, MaxHeight = 2160;
    constexpr float Aspect = 16.0f / 9.0f;

    struct Rgb { float r = 0, g = 0, b = 0; };
    Rgb operator*(Rgb c, float f) { return { c.r * f, c.g * f, c.b * f }; }
    Rgb operator+(Rgb a, Rgb b) { return { a.r + b.r, a.g + b.g, a.b + b.b }; }
    Rgb Mix(Rgb a, Rgb b, float t) { return a * (1 - t) + b * t; }
    float Smooth(float from, float to, float v)
    {
        float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    }

    // An out-of-focus light: a soft disc that is a little brighter at its rim.
    struct Light { float x, y, radius, strength; Rgb color; };

    std::vector<Light> Lights(uint32_t seed, int count, float top, float bottom, const std::vector<Rgb>& colors)
    {
        std::mt19937 random(seed);
        auto next = [&] { return static_cast<float>(random() % 10000) / 10000.0f; }; // the same on every PC
        std::vector<Light> lights;
        for (int i = 0; i < count; ++i)
        {
            Light l{};
            l.x = next() * (Aspect + 0.2f) - 0.1f;
            l.y = top + next() * (bottom - top);
            l.radius = 0.018f + 0.065f * next() * next();
            l.strength = 0.10f + 0.32f * next();
            l.color = colors[random() % colors.size()];
            lights.push_back(l);
        }
        return lights;
    }

    void Paint(const Light& l, float brightness, std::vector<Rgb>& picture)
    {
        const float limit = l.radius * 1.12f;
        const int left = std::max(0, static_cast<int>((l.x - limit) * SceneHeight)), right = std::min<int>(SceneWidth, static_cast<int>((l.x + limit) * SceneHeight) + 1);
        const int top = std::max(0, static_cast<int>((l.y - limit) * SceneHeight)), bottom = std::min<int>(SceneHeight, static_cast<int>((l.y + limit) * SceneHeight) + 1);
        for (int y = top; y < bottom; ++y) for (int x = left; x < right; ++x)
        {
            float dx = (x + 0.5f) / SceneHeight - l.x, dy = (y + 0.5f) / SceneHeight - l.y;
            float d = std::sqrt(dx * dx + dy * dy) / l.radius;
            float disc = 1 - Smooth(0.88f, 1.12f, d);
            Rgb& pixel = picture[size_t(y) * SceneWidth + x];
            pixel = pixel + l.color * (brightness * l.strength * disc * (0.75f + 0.25f * Smooth(0.5f, 0.95f, d)));
        }
    }

    // x: 0..16/9, y: 0..1 from the top.
    template <typename F>
    std::shared_ptr<const BackgroundImage> Draw(F&& color, const std::vector<Light>& lights = {}, float brightness = 1)
    {
        std::vector<Rgb> picture(size_t(SceneWidth) * SceneHeight);
        for (uint32_t y = 0; y < SceneHeight; ++y)
            for (uint32_t x = 0; x < SceneWidth; ++x)
                picture[size_t(y) * SceneWidth + x] = color((x + 0.5f) / SceneHeight, (y + 0.5f) / SceneHeight);
        for (const Light& light : lights) Paint(light, brightness, picture);

        auto image = std::make_shared<BackgroundImage>();
        image->width = SceneWidth;
        image->height = SceneHeight;
        image->bgra.resize(size_t(SceneWidth) * SceneHeight);
        std::minstd_rand random(7);
        for (uint32_t y = 0; y < SceneHeight; ++y)
            for (uint32_t x = 0; x < SceneWidth; ++x)
            {
                Rgb c = picture[size_t(y) * SceneWidth + x];
                // A little noise, so that dark gradients don't show steps.
                float noise = static_cast<float>(random() % 1024) / 1024.0f;
                auto byte = [&](float v) { return static_cast<uint32_t>(std::clamp(v * 255.0f + noise, 0.0f, 255.0f)); };
                image->bgra[size_t(y) * SceneWidth + x] = 0xFF000000u | (byte(c.r) << 16) | (byte(c.g) << 8) | byte(c.b);
            }
        return image;
    }

    float Distance(float x, float y, float cx, float cy) { return std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)); }
}

const wchar_t* background::SceneName(int id)
{
    static const wchar_t* const names[SceneCount] = { L"Studio", L"Velvet curtain", L"Warm lights", L"City night", L"Soft daylight" };
    return id >= 1 && id <= SceneCount ? names[id - 1] : nullptr;
}

std::shared_ptr<const BackgroundImage> background::Scene(int id)
{
    switch (id)
    {
    case 1: // grey paper backdrop with a light on it
        return Draw([](float x, float y) {
            float glow = 1 - Smooth(0.0f, 1.05f, Distance(x, y, Aspect * 0.5f, 0.42f));
            return Mix({ 0.055f, 0.058f, 0.068f }, { 0.40f, 0.41f, 0.44f }, glow);
        });
    case 2: // folds of a plum curtain
        return Draw([](float x, float y) {
            float warp = x * 40 + 1.4f * std::sin(x * 6.3f + 0.6f) + 0.35f * std::sin(y * 2.2f + x * 9);
            float fold = 0.5f + 0.5f * std::sin(warp);
            float light = 0.34f + 0.66f * std::pow(fold, 1.3f);
            float sheen = std::pow(fold, 14.0f) * 0.22f;
            float spot = 0.42f + 0.58f * (1 - Smooth(0.15f, 1.15f, Distance(x, y, Aspect * 0.5f, 0.35f)));
            return (Rgb{ 0.40f, 0.075f, 0.26f } * light + Rgb{ 0.75f, 0.35f, 0.62f } * sheen) * spot;
        });
    case 3: // fairy lights, out of focus
    {
        auto lights = Lights(11, 90, 0.0f, 0.95f, { { 1.0f, 0.72f, 0.36f }, { 1.0f, 0.60f, 0.25f }, { 1.0f, 0.82f, 0.55f } });
        return Draw([](float, float y) { return Mix({ 0.16f, 0.085f, 0.05f }, { 0.055f, 0.03f, 0.025f }, y); }, lights, 0.85f);
    }
    case 4: // a city from a window at night, out of focus
    {
        auto lights = Lights(29, 170, 0.42f, 1.0f, { { 1.0f, 0.70f, 0.35f }, { 0.45f, 0.70f, 1.0f }, { 1.0f, 0.35f, 0.40f }, { 1.0f, 0.90f, 0.75f }, { 0.35f, 0.90f, 0.85f } });
        return Draw([](float, float y) {
            Rgb sky = Mix({ 0.018f, 0.026f, 0.065f }, { 0.13f, 0.09f, 0.19f }, Smooth(0.0f, 0.62f, y));
            return Mix(sky, { 0.035f, 0.035f, 0.065f }, Smooth(0.55f, 0.85f, y));
        }, lights, 0.9f);
    }
    case 5: // a bright wall with light from a window
        return Draw([](float x, float y) {
            Rgb wall = Mix({ 0.88f, 0.865f, 0.835f }, { 0.72f, 0.70f, 0.68f }, Smooth(0.0f, 1.9f, x * 0.8f + y * 0.7f));
            float across = x + y * 0.55f, light = 0;
            for (int pane = 0; pane < 2; ++pane)
            {
                float left = 0.42f + pane * 0.42f;
                light += Smooth(left - 0.06f, left + 0.06f, across) * (1 - Smooth(left + 0.27f, left + 0.41f, across));
            }
            light *= Smooth(0.02f, 0.20f, y) * (1 - Smooth(0.62f, 0.92f, y));
            return wall + Rgb{ 0.11f, 0.095f, 0.06f } * light;
        });
    default:
        return nullptr;
    }
}

std::shared_ptr<const BackgroundImage> background::Load(const wchar_t* path, std::wstring& error)
{
    error.clear();
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    UINT width = 0, height = 0;
    if (SUCCEEDED(hr)) hr = frame->GetSize(&width, &height);
    if (FAILED(hr))
    {
        error = hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)
            ? L"The picture wasn't found." : L"Windows can't open this as a picture. Try a JPEG or PNG file.";
        return nullptr;
    }
    if (width < 16 || height < 16 || uint64_t(width) * height > 250'000'000)
    {
        error = L"The picture is too small or too large.";
        return nullptr;
    }

    // Photos taken with a turned phone say so in their metadata.
    WICBitmapTransformOptions turn = WICBitmapTransformRotate0;
    bool sideways = false;
    ComPtr<IWICMetadataQueryReader> metadata;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&metadata)))
    {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(metadata->GetMetadataByName(L"System.Photo.Orientation", &value)) && value.vt == VT_UI2)
        {
            if (value.uiVal == 3) turn = WICBitmapTransformRotate180;
            else if (value.uiVal == 6) turn = WICBitmapTransformRotate90;
            else if (value.uiVal == 8) turn = WICBitmapTransformRotate270;
            sideways = value.uiVal == 6 || value.uiVal == 8;
        }
        PropVariantClear(&value);
    }

    // Crop the centre to 16:9 (9:16 while the photo is still on its side), then shrink it to 4K at most.
    const uint64_t ratioW = sideways ? 9 : 16, ratioH = sideways ? 16 : 9;
    WICRect crop{ 0, 0, static_cast<INT>(width), static_cast<INT>(height) };
    if (width * ratioH > height * ratioW) crop.Width = static_cast<INT>(height * ratioW / ratioH);
    else crop.Height = static_cast<INT>(width * ratioH / ratioW);
    crop.X = (static_cast<INT>(width) - crop.Width) / 2;
    crop.Y = (static_cast<INT>(height) - crop.Height) / 2;
    const UINT limitW = sideways ? MaxHeight : MaxWidth, limitH = sideways ? MaxWidth : MaxHeight;
    const UINT targetW = std::min<UINT>(crop.Width, limitW), targetH = std::min<UINT>(crop.Height, limitH);

    ComPtr<IWICBitmapClipper> clipper;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICBitmapFlipRotator> rotator;
    hr = factory->CreateBitmapClipper(&clipper);
    if (SUCCEEDED(hr)) hr = clipper->Initialize(frame.Get(), &crop);
    if (SUCCEEDED(hr)) hr = factory->CreateBitmapScaler(&scaler);
    if (SUCCEEDED(hr)) hr = scaler->Initialize(clipper.Get(), targetW, targetH, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) hr = converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) hr = factory->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &bitmap);
    if (SUCCEEDED(hr)) hr = factory->CreateBitmapFlipRotator(&rotator);
    if (SUCCEEDED(hr)) hr = rotator->Initialize(bitmap.Get(), turn);

    auto image = std::make_shared<BackgroundImage>();
    if (SUCCEEDED(hr)) hr = rotator->GetSize(&image->width, &image->height);
    if (SUCCEEDED(hr))
    {
        image->bgra.resize(size_t(image->width) * image->height);
        hr = rotator->CopyPixels(nullptr, image->width * 4, static_cast<UINT>(image->bgra.size() * 4), reinterpret_cast<BYTE*>(image->bgra.data()));
    }
    if (FAILED(hr))
    {
        error = L"The picture is damaged or can't be read.";
        return nullptr;
    }
    return image;
}
