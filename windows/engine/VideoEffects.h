#pragma once

#include "Effects.h"
#include "H264Decoder.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <functional>
#include <future>
#include <memory>
#include <vector>

class GpuDevice;

// GPU pass that turns a decoded NV12 frame into the virtual camera's NV12 output (format chosen by the
// user): framing crop + scaling, letterboxing, mirror/rotate and face retouching (skin smoothing on
// luma, redness reduction on chroma), another background behind the people and colour grading with a 3D table,
// and the app's overlay on top, all in two pixel-shader passes. A moving frame gets a pass of its own first.
class VideoEffects
{
public:
    // Planes of the final output, valid during the callback.
    using OutputCallback = std::function<void(const uint8_t* y, UINT yPitch, const uint8_t* uv, UINT uvPitch)>;

    HRESULT Initialize(GpuDevice* gpu, UINT outputWidth, UINT outputHeight);
    // Changes the output size (call from the processing thread).
    HRESULT SetOutputSize(UINT width, UINT height);
    bool IsReady() const { return m_ready; }
    // The moving frame is still being prepared; pictures don't show it yet.
    bool IsFrameLoading() const { return m_frameCompiling.valid(); }
    HRESULT Process(const DecodedFrame& frame, const FrameParams& params, const OutputCallback& onOutput);
    // The whole picture shrunk to w x h (even sizes), stretched if its shape differs: NV12 without gaps.
    HRESULT ReadSmall(const DecodedFrame& frame, UINT w, UINT h, std::vector<uint8_t>& nv12);

private:
    HRESULT CreateOutputs(UINT width, UINT height);
    HRESULT EnsureInput(UINT width, UINT height);
    HRESULT Upload(const DecodedFrame& frame);
    HRESULT FixColors(); // BT.601 to BT.709
    HRESULT EnsureBadge();
    HRESULT EnsureBackground(const std::shared_ptr<const BackgroundImage>& image);
    HRESULT UploadOutline(const Outline& outline);
    HRESULT UploadShape(const Outline& outline);
    // If it fails, it tries again with the next frame.
    HRESULT EnsureOverlay(const OverlayImage* image);
    // Draws the moving frame into m_frameView. If that fails, the picture is shown without it.
    bool DrawFrame(const AnimatedFrame& frame);
    struct Small
    {
        UINT w = 0, h = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> y, uv, readY, readUV;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> targetY, targetUV;
    };
    HRESULT DrawRoom(UINT width, UINT height, int strength);
    HRESULT EnsureSmall(UINT w, UINT h, Small*& result);
    HRESULT EnsureLut(const std::shared_ptr<const ColorLut>& lut);

    GpuDevice* m_gpu = nullptr;
    bool m_ready = false;
    UINT m_outW = 0, m_outH = 0;
    UINT m_inW = 0, m_inH = 0;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psY;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psUV;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_sampler;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_constants;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_input;       // NV12, shader-readable copy of the decoded frame
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_inputUpload; // NV12 staging for software-decoded frames
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_inputY;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_inputUV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_sourceY;  // what the shaders read: the input, or the
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_sourceUV; // corrected copy below
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_fixY;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_fixUV;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_fixedTargetY; // as large as the input
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_fixedTargetUV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_fixedY;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_fixedUV;

    std::shared_ptr<const ColorLut> m_lut; // the table m_lutView holds
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_lutView;

    std::shared_ptr<const BackgroundImage> m_background; // the picture m_backgroundView holds
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_backgroundView;
    UINT m_outlineW = 0, m_outlineH = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_outline;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_outlineView;
    int m_missedOutlines = 0; // in a row, while the light is on
    std::vector<NormRect> m_lightFaces; // the faces, following smoothly so that the light doesn't tremble
    std::vector<float> m_shape; // the outline as soft hills, so that light can fall on them; follows it smoothly
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_shapeTexture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_shapeView;

    uint64_t m_overlayId = 0; // the overlay m_overlayTexture holds; 0 = none
    UINT m_overlayW = 0, m_overlayH = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_overlayTexture;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_overlayUpload; // staging, same size
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_overlayView;

    int m_frameStyle = 0; // the style m_framePixels was made for, also when that failed; 0 = none
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_framePixels;
    std::future<Microsoft::WRL::ComPtr<ID3D11PixelShader>> m_frameCompiling;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_frameConstants;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_frameTexture; // premultiplied alpha, at most 1080 rows
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_frameTarget;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_frameView;
    UINT m_frameW = 0, m_frameH = 0;

    std::vector<std::unique_ptr<Small>> m_smalls; // one per size that was asked for
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_shrinkY;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_shrinkUV;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_shrinkConstants;

    UINT m_roomW = 0, m_roomH = 0;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_roomPixels;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_blurPixels;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_roomConstants;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_roomTarget[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_roomView[2];

    UINT m_badgeFor = 0; // output height m_badgeView was drawn for
    UINT m_badgeW = 0, m_badgeH = 0;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_badgeView;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_outY;  // R8, full resolution
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_outUV; // R8G8, half resolution
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_rtvY;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_rtvUV;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_readY;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_readUV;
};
