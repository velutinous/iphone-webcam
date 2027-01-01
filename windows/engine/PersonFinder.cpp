#include "PersonFinder.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>

namespace
{
    constexpr size_t Pixels = size_t(PersonFinder::Width) * PersonFinder::Height;

    std::wstring Widen(const char* text)
    {
        return std::wstring(text, text + strlen(text)); // ONNX Runtime's messages are English
    }
}

struct PersonFinder::Model
{
    Ort::Env env{ ORT_LOGGING_LEVEL_ERROR, "Velvet" };
    Ort::Session session{ nullptr };
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::string inputName, outputName;
    std::vector<int64_t> inputShape;
    bool planar = false; // all red values first, then green, then blue; otherwise pixel by pixel
    std::vector<float> input;
};

PersonFinder::PersonFinder() = default;
PersonFinder::~PersonFinder() = default;

bool PersonFinder::Start(const std::wstring& folder, std::wstring& error)
{
    m_model.reset();
    m_last.clear();

    // Always with the full path: Windows has an older onnxruntime.dll of its own.
    wchar_t full[MAX_PATH]{};
    const DWORD length = GetFullPathNameW(folder.c_str(), MAX_PATH, full, nullptr);
    if (length == 0 || length >= MAX_PATH)
    {
        error = L"The folder of the person finder can't be used.";
        return false;
    }
    const std::wstring path = full;
    HMODULE library = LoadLibraryExW((path + L"\\onnxruntime.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library)
    {
        error = L"onnxruntime.dll can't be loaded (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    // The library stays loaded until Velvet closes.
    auto getBase = reinterpret_cast<const OrtApiBase*(ORT_API_CALL*)()>(GetProcAddress(library, "OrtGetApiBase"));
    const OrtApi* api = getBase ? getBase()->GetApi(ORT_API_VERSION) : nullptr;
    if (!api)
    {
        error = L"onnxruntime.dll has the wrong version.";
        return false;
    }
    Ort::InitApi(api);

    try
    {
        auto model = std::make_unique<Model>();
        Ort::SessionOptions options;
        // All on the caller's thread: with its priority raised, that's far steadier than waiting for helpers.
        options.SetIntraOpNumThreads(1);
        options.SetInterOpNumThreads(1);
        options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
        model->session = Ort::Session(model->env, (path + L"\\person.onnx").c_str(), options);

        Ort::AllocatorWithDefaultOptions allocator;
        if (model->session.GetInputCount() != 1 || model->session.GetOutputCount() < 1)
        {
            error = L"person.onnx isn't the expected model.";
            return false;
        }
        model->inputName = model->session.GetInputNameAllocated(0, allocator).get();
        model->outputName = model->session.GetOutputNameAllocated(0, allocator).get();
        const auto shape = model->session.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        // Sizes the model leaves open are given as -1.
        auto fits = [&](size_t i, int64_t size) { return shape[i] == size || shape[i] < 0; };
        if (shape.size() == 4 && fits(0, 1) && shape[1] == 3 && fits(2, Height) && fits(3, Width)) model->planar = true;
        else if (!(shape.size() == 4 && fits(0, 1) && fits(1, Height) && fits(2, Width) && shape[3] == 3))
        {
            error = L"person.onnx isn't the expected model.";
            return false;
        }
        if (model->planar) model->inputShape = { 1, 3, Height, Width };
        else model->inputShape = { 1, Height, Width, 3 };
        model->input.resize(Pixels * 3);
        m_model = std::move(model);
        return true;
    }
    catch (const Ort::Exception& e)
    {
        error = L"The person finder can't start: " + Widen(e.what());
        return false;
    }
}

bool PersonFinder::Find(const std::vector<uint8_t>& nv12, Outline& outline)
{
    outline = {};
    if (!m_model || nv12.size() != Pixels * 3 / 2) return false;
    Model& model = *m_model;

    // The model wants red, green and blue from 0 to 1.
    for (uint32_t y = 0; y < Height; ++y) for (uint32_t x = 0; x < Width; ++x)
    {
        const size_t i = size_t(y) * Width + x;
        const uint8_t* c = &nv12[Pixels + size_t(y / 2) * Width + (x & ~1u)];
        const float l = (nv12[i] - 16) / 219.0f, cb = (c[0] - 128) / 224.0f, cr = (c[1] - 128) / 224.0f;
        const float rgb[3] = { l + 1.5748f * cr, l - 0.187324f * cb - 0.468124f * cr, l + 1.8556f * cb };
        for (size_t k = 0; k < 3; ++k) model.input[model.planar ? k * Pixels + i : i * 3 + k] = std::clamp(rgb[k], 0.0f, 1.0f);
    }

    try
    {
        Ort::Value input = Ort::Value::CreateTensor<float>(model.memory, model.input.data(), model.input.size(), model.inputShape.data(), model.inputShape.size());
        const char* inputs[] = { model.inputName.c_str() };
        const char* outputs[] = { model.outputName.c_str() };
        auto result = model.session.Run(Ort::RunOptions{ nullptr }, inputs, &input, 1, outputs, 1);
        if (result.empty() || !result[0].IsTensor() || result[0].GetTensorTypeAndShapeInfo().GetElementCount() != Pixels) return false;
        const float* values = result[0].GetTensorData<float>();

        const bool follows = m_last.size() == Pixels;
        m_last.resize(Pixels);
        outline.pixels.resize(Pixels);
        for (size_t i = 0; i < Pixels; ++i)
        {
            float now = std::isfinite(values[i]) ? std::clamp(values[i], 0.0f, 1.0f) : 0.0f;
            // Calms trembling edges. Bigger changes count at once, so that nothing stays behind when someone moves.
            if (follows && std::abs(now - m_last[i]) < 0.3f) now = m_last[i] + (now - m_last[i]) * 0.7f;
            m_last[i] = now;
            outline.pixels[i] = static_cast<uint8_t>(now * 255 + 0.5f);
        }
    }
    catch (const Ort::Exception&)
    {
        m_last.clear();
        outline = {};
        return false;
    }
    outline.width = Width;
    outline.height = Height;
    return true;
}

void PersonFinder::Reset()
{
    m_last.clear();
}
