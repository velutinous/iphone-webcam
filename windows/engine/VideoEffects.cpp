#include "VideoEffects.h"
#include "Badge.h"
#include "GpuDevice.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <system_error>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr int MaxFaces = 4;
    constexpr UINT ShapeWidth = 96, ShapeHeight = 54;
    constexpr UINT MaxRoomHeight = 270; // of the small picture the blurred room is made from

    // Must match the cbuffer layout in the shader (HLSL packs into 16-byte registers).
    struct alignas(16) Constants
    {
        float crop[4];      // visible part of the input: x, y, w, h (normalized)
        float content[4];   // where the picture goes in the output (letterboxing): x, y, w, h
        float inputSize[2]; // visible input size in pixels
        float uvScale[2];   // visible size / texture size (decoded textures can be padded, e.g. 1088 rows)
        float flip[2];
        float redness;
        float smoothing;
        int faceCount;      // -1: no face information -> retouch all skin-coloured pixels
        float texel[2];     // 1 / texture size (luma), to keep samples inside the visible area
        float pad;
        float faces[MaxFaces][4]; // ellipses: centre x, y and radii x, y (normalized input coordinates)
        float lutStrength;
        float contrast;
        float saturation;
        float vignette;
        float lutSize;
        float gradeOn;      // 0: leave the colours exactly as they are
        float pad2[2];
        float badge[4];     // where the badge goes in the output: x, y, w, h; w = 0 hides it
        float outlineTexel[2]; // 1 / outline size
        float backgroundOn;    // instead of the room, show 1: the background picture, 2: the blurred room
        float hasOutline;      // 0: nobody is known to be in this frame, so the background covers all of it
        float backgroundLod;   // detail level that fits the output size
        float overlayOn;       // 1: lay the overlay over the picture
        float frameOn;         // 1: put the moving frame around the picture
        float pad3;
        float lightDirection[3]; // towards the light in the input picture: right, down, towards the viewer
        float lightStrength;     // 0: no light
        float lightColor[3];
        float lightFaceCount;
        float lightFaces[MaxFaces][4]; // heads: centre x, y and radii x, y (normalized input coordinates)
    };
    static_assert(sizeof(Constants) == 320);

    struct alignas(16) RoomConstants
    {
        float size[2]; // of the small picture
        float step[2]; // from one pixel to the next, in the direction of blurring
        float sigma;   // in pixels
        float pad[3];
    };

    const char ShaderSource[] = R"hlsl(
Texture2D<float>  InY  : register(t0);
Texture2D<float2> InUV : register(t1);
Texture3D<float4> Lut  : register(t2);
Texture2D<float4> BadgeImage : register(t3); // premultiplied alpha
Texture2D<float4> Background : register(t4);
Texture2D<float>  Outline : register(t5);    // covers the whole input picture
Texture2D<float>  Shape : register(t6);      // same area: how far the people stand out, very smooth
Texture2D<float4> OverlayImage : register(t7); // premultiplied alpha, covers the whole output
Texture2D<float4> FrameImage : register(t8);   // same
Texture2D<float4> Room : register(t9);         // blurred (Y, Cb, Cr) x a; a: how much room there is nearby; covers the input
SamplerState Linear    : register(s0);

cbuffer Params : register(b0)
{
    float4 Crop;
    float4 Content;
    float2 InputSize;
    float2 UVScale;
    float2 Flip;
    float  Redness;
    float  Smoothing;
    int    FaceCount;
    float2 Texel;
    float  Pad;
    float4 Faces[4];
    float  LutStrength;
    float  Contrast;
    float  Saturation;
    float  Vignette;
    float  LutSize;
    float  GradeOn;
    float2 Pad2;
    float4 Badge;
    float2 OutlineTexel;
    float  BackgroundOn;
    float  HasOutline;
    float  BackgroundLod;
    float  OverlayOn;
    float  FrameOn;
    float  Pad3;
    float3 LightDirection;
    float  LightStrength;
    float3 LightColor;
    float  LightFaceCount;
    float4 LightFaces[4];
};

cbuffer RoomParams : register(b1)
{
    float2 RoomSize;
    float2 RoomStep;
    float  RoomSigma;
    float3 RoomPad;
};

// Keep samples inside the visible picture: decoded textures can have padding rows (e.g. 1088 for
// 1080p) that the bilinear filter would otherwise blend into the edge.
float2 ClampY(float2 t)  { return clamp(t, 0.5 * Texel, UVScale - 0.5 * Texel); }
float2 ClampUV(float2 t) { return clamp(t, Texel, UVScale - Texel); } // chroma texels are 2x larger

struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut VS(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uv;
    return o;
}

// Output position -> normalized input position. Returns false outside the picture (letterbox).
bool MapToInput(float2 outUV, out float2 p)
{
    if (Flip.x > 0.5) outUV.x = 1 - outUV.x;
    if (Flip.y > 0.5) outUV.y = 1 - outUV.y;
    float2 c = (outUV - Content.xy) / Content.zw;
    p = Crop.xy + c * Crop.zw;
    return all(c >= 0) && all(c <= 1);
}

// Soft YCbCr skin-tone classifier (Cb 77..127, Cr 133..173 in 8-bit video levels).
float SkinWeight(float2 cbcr)
{
    float cb = cbcr.x * 255, cr = cbcr.y * 255;
    return smoothstep(70, 82, cb) * (1 - smoothstep(122, 134, cb)) *
           smoothstep(128, 140, cr) * (1 - smoothstep(170, 186, cr));
}

// 1 inside the (enlarged) face ellipses with a soft edge; 1 everywhere when there is no face info.
float FaceMask(float2 p)
{
    if (FaceCount < 0) return 1;
    float m = 0;
    for (int i = 0; i < FaceCount; i++)
    {
        float2 d = (p - Faces[i].xy) / Faces[i].zw;
        m = max(m, 1 - smoothstep(0.6, 1.0, dot(d, d)));
    }
    return m;
}

// Chroma at a position, with the redness of faces reduced.
float2 Chroma(float2 p)
{
    float2 cbcr = InUV.SampleLevel(Linear, ClampUV(p * UVScale), 0);
    if (Redness > 0.001)
    {
        float mask = SkinWeight(cbcr) * FaceMask(p);
        // Pull Cr (red difference) towards a neutral skin tone; nudge Cb slightly to stay natural.
        float excess = max(0, cbcr.y - 142.0 / 255);
        cbcr.y -= excess * Redness * mask * 0.9;
        cbcr.x += excess * Redness * mask * 0.2;
    }
    return cbcr;
}

// Colour grading in RGB (the stream is BT.709 video range): contrast and saturation, then the
// colour table, then darker corners.
float3 Grade(float y, float2 cbcr, float2 p)
{
    y = (y * 255 - 16) / 219;
    float cb = (cbcr.x * 255 - 128) / 224, cr = (cbcr.y * 255 - 128) / 224;
    float3 c = saturate(float3(y + 1.5748 * cr, y - 0.187324 * cb - 0.468124 * cr, y + 1.8556 * cb));

    c = Contrast >= 0 ? lerp(c, c * c * (3 - 2 * c), Contrast) : lerp(c, 0.5, -Contrast * 0.5);
    float grey = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = saturate(lerp(grey.xxx, c, 1 + Saturation));
    if (LutStrength > 0.001)
    {
        float3 graded = Lut.SampleLevel(Linear, (c * (LutSize - 1) + 0.5) / LutSize, 0).rgb;
        c = lerp(c, graded, LutStrength);
    }
    float corner = length((p - Crop.xy) / Crop.zw - 0.5) * 1.41421356; // 0 in the centre, 1 in the corners
    return c * (1 - Vignette * 0.8 * smoothstep(0.35, 1.05, corner));
}

// How much of the person (1) or the background (0) to show. The outline is much coarser than the
// picture, so near its edge every pixel sides with the outline of similarly bright neighbours: that
// follows hair and shoulders. The edge is then pulled in a little, so no rim of the room stays visible.
float PersonAt(float2 p)
{
    if (HasOutline < 0.5) return 0;
    float m = Outline.SampleLevel(Linear, p, 0);
    // Is an edge nearby? The outline can be off by a few of its pixels, so look that far.
    float low = m, high = m;
    [unroll] for (int k = 0; k < 8; k++)
    {
        float a = k * 0.7853982;
        float s = Outline.SampleLevel(Linear, p + float2(cos(a), sin(a)) * OutlineTexel * 3, 0);
        low = min(low, s);
        high = max(high, s);
    }
    if (low < 0.98 && high > 0.02)
    {
        float here = InY.SampleLevel(Linear, ClampY(p * UVScale), 0);
        float sum = 0, weight = 0;
        [unroll] for (int j = -2; j <= 2; j++)
        [unroll] for (int i = -2; i <= 2; i++)
        {
            float2 q = p + float2(i, j) * OutlineTexel * 1.6;
            float d = (InY.SampleLevel(Linear, ClampY(q * UVScale), 0) - here) * 9;
            float w = exp(-d * d - (i * i + j * j) * 0.12);
            sum += w * Outline.SampleLevel(Linear, q, 0);
            weight += w;
        }
        m = sum / weight;
    }
    return smoothstep(0.35, 0.9, m);
}

// Shines the studio light on a pixel (Y, Cb, Cr) of a person. The slopes of the shape say which way
// the skin or clothes face. White stays white and black stays black, so nothing burns out.
float3 Relight(float3 yuv, float2 p, float person)
{
    if (LightStrength <= 0 || person <= 0) return yuv;
    const float2 cell = float2(1.0 / 96, 1.0 / 54) * 1.5;
    float2 slope = float2(Shape.SampleLevel(Linear, p + float2(cell.x, 0), 0) - Shape.SampleLevel(Linear, p - float2(cell.x, 0), 0),
                          Shape.SampleLevel(Linear, p + float2(0, cell.y), 0) - Shape.SampleLevel(Linear, p - float2(0, cell.y), 0));
    float3 normal = normalize(float3(-slope * 8.0, 1));
    // The outline is flat across the middle of a face, so faces are treated as balls.
    for (int i = 0; i < (int)LightFaceCount; i++)
    {
        float2 d = (p - LightFaces[i].xy) / LightFaces[i].zw;
        float r = length(d);
        float2 side = d * min(1, 0.92 / max(r, 0.001));
        float3 ball = float3(side, sqrt(1 - dot(side, side)));
        normal = normalize(lerp(normal, ball, 1 - smoothstep(0.7, 1.6, r)));
    }
    float lit = saturate((dot(normal, LightDirection) + 0.2) / 1.2);
    lit *= lit;

    float y = (yuv.x * 255 - 16) / 219;
    float cb = (yuv.y * 255 - 128) / 224, cr = (yuv.z * 255 - 128) / 224;
    float3 c = saturate(float3(y + 1.5748 * cr, y - 0.187324 * cb - 0.468124 * cr, y + 1.8556 * cb));
    float3 linearColor = c * c;
    float3 gain = LightStrength * 3.4 * lit * LightColor;
    float3 bright = linearColor * (1 + gain) / (1 + gain * linearColor);
    bright *= 1 - 0.45 * LightStrength * (1 - lit) * (1 - lit); // a little deeper on the side away from the light
    c = lerp(c, sqrt(bright), person);

    float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    return float3(luma * 219 + 16, float2((c.b - luma) / 1.8556, (c.r - luma) / 1.5748) * 224 + 128) / 255;
}

// The background is placed in the output, so mirroring and zooming don't change it.
float3 BackgroundAt(float2 outUV, float extraLod)
{
    float3 c = Background.SampleLevel(Linear, outUV, BackgroundLod + extraLod).rgb;
    float y = dot(c, float3(0.2126, 0.7152, 0.0722));
    return float3(y * 219 + 16, float2((c.b - y) / 1.8556, (c.r - y) / 1.5748) * 224 + 128) / 255;
}

// What to show instead of the room. The blurred room belongs to the input, so it moves and zooms with it.
float3 Behind(float2 outUV, float2 p, float extraLod)
{
    if (BackgroundOn < 1.5) return BackgroundAt(outUV, extraLod);
    float4 c = Room.SampleLevel(Linear, p, 0);
    return c.rgb / max(c.a, 0.0001);
}
// Black bars beside pictures of another shape; a background picture covers them.
bool IsBar(bool inside) { return !inside && (BackgroundOn < 0.5 || BackgroundOn > 1.5); }

// The small picture of the room. People count almost nothing, so that their colours don't glow into it.
float4 PS_Room(VSOut i) : SV_Target
{
    float3 sum = 0;
    [unroll] for (int y = 0; y < 4; y++) [unroll] for (int x = 0; x < 4; x++)
    {
        float2 t = (i.uv + (float2(x, y) - 1.5) / 4 / RoomSize) * UVScale;
        sum += float3(InY.SampleLevel(Linear, ClampY(t), 0), InUV.SampleLevel(Linear, ClampUV(t), 0));
    }
    float person = 0;
    if (HasOutline > 0.5)
    {
        // A little wider than the outline, which can be off by a few of its pixels
        [unroll] for (int v = -1; v <= 1; v++) [unroll] for (int u = -1; u <= 1; u++)
            person = max(person, Outline.SampleLevel(Linear, i.uv + float2(u, v) * OutlineTexel * 2, 0));
    }
    float room = max(1 - smoothstep(0.05, 0.4, person), 0.004);
    return float4(sum / 16 * room, room);
}

float4 PS_Blur(VSOut i) : SV_Target
{
    float4 sum = 0;
    float weight = 0;
    int reach = (int)ceil(RoomSigma * 2.5);
    [loop] for (int k = -reach; k <= reach; k++)
    {
        float2 q = i.uv + RoomStep * k;
        // Beyond the edge the outermost pixels would count again and again, and show as a rim.
        float w = any(q < 0) || any(q > 1) ? 0 : exp(-k * k / (2 * RoomSigma * RoomSigma));
        sum += Room.SampleLevel(Linear, q, 0) * w;
        weight += w;
    }
    return sum / weight;
}

// The badge is placed in the output, so mirroring, zooming and colours don't change it.
float4 BadgeAt(float2 outUV)
{
    if (Badge.z <= 0) return 0;
    float2 c = (outUV - Badge.xy) / Badge.zw;
    if (any(c < 0) || any(c > 1)) return 0;
    return BadgeImage.SampleLevel(Linear, c, 0);
}

// Also placed in the output. Lies over everything but the badge; the moving frame is right under it.
float4 OverlayAt(float2 outUV)
{
    float4 o = OverlayOn < 0.5 ? 0 : OverlayImage.SampleLevel(Linear, outUV, 0);
    if (FrameOn > 0.5) o += FrameImage.SampleLevel(Linear, outUV, 0) * (1 - o.a);
    return o;
}

float PictureY(VSOut i)
{
    float2 p;
    bool inside = MapToInput(i.uv, p);
    if (IsBar(inside)) return 16.0 / 255;
    float person = 1;
    float3 behind = 0;
    if (BackgroundOn > 0.5)
    {
        person = inside ? PersonAt(p) : 0;
        behind = Behind(i.uv, p, 0);
        if (person <= 0) return GradeOn > 0.5 ? (dot(Grade(behind.x, behind.yz, p), float3(0.2126, 0.7152, 0.0722)) * 219 + 16) / 255 : behind.x;
    }
    float2 t = p * UVScale;
    float y = InY.SampleLevel(Linear, ClampY(t), 0);

    if (Smoothing > 0.001)
    {
        float mask = SkinWeight(InUV.SampleLevel(Linear, ClampUV(t), 0)) * FaceMask(p) * Smoothing;
        if (mask > 0.001)
        {
            // Edge-preserving (bilateral) blur: averages similar luma, keeps eyes/hair/edges sharp.
            float2 texel = UVScale / InputSize;
            float radius = max(1.5, InputSize.y / 300.0);
            float sum = y, weight = 1;
            [unroll] for (int k = 0; k < 12; k++)
            {
                float a = k * 0.5235988;
                float2 dir = float2(cos(a), sin(a)) * texel * radius;
                [unroll] for (int ring = 1; ring <= 2; ring++)
                {
                    float s = InY.SampleLevel(Linear, ClampY(t + dir * ring), 0);
                    float d = (s - y) * 18;
                    float w = exp(-d * d) * (ring == 1 ? 1.0 : 0.6);
                    sum += s * w;
                    weight += w;
                }
            }
            y = lerp(y, sum / weight, saturate(mask));
        }
    }
    float3 yuv = float3(y, GradeOn > 0.5 || LightStrength > 0 ? Chroma(p) : float2(0.5, 0.5));
    if (LightStrength > 0) yuv = Relight(yuv, p, BackgroundOn > 0.5 ? 1 : PersonAt(p));
    yuv = lerp(behind, yuv, person);
    y = yuv.x;
    if (GradeOn > 0.5) y = (dot(Grade(y, yuv.yz, p), float3(0.2126, 0.7152, 0.0722)) * 219 + 16) / 255;
    return y;
}

float PS_Y(VSOut i) : SV_Target
{
    float4 b = BadgeAt(i.uv);
    if (b.a > 0.999) return (dot(b.rgb, float3(0.2126, 0.7152, 0.0722)) * 219 + 16) / 255;
    float4 o = OverlayAt(i.uv);
    float y = 0;
    [branch] if (o.a <= 0.999) y = PictureY(i); // else it's hidden anyway
    y = y * (1 - o.a) + (dot(o.rgb, float3(0.2126, 0.7152, 0.0722)) * 219 + 16 * o.a) / 255;
    return y * (1 - b.a) + (dot(b.rgb, float3(0.2126, 0.7152, 0.0722)) * 219 + 16 * b.a) / 255;
}

float2 PictureUV(VSOut i)
{
    float2 p;
    bool inside = MapToInput(i.uv, p);
    if (IsBar(inside)) return float2(128.0 / 255, 128.0 / 255);
    float person = 1;
    float3 behind = 0;
    if (BackgroundOn > 0.5)
    {
        person = inside ? PersonAt(p) : 0;
        behind = Behind(i.uv, p, 1);
    }
    float3 yuv = float3(0, Chroma(p));
    if (GradeOn > 0.5 || LightStrength > 0) yuv.x = InY.SampleLevel(Linear, ClampY(p * UVScale), 0);
    if (LightStrength > 0) yuv = Relight(yuv, p, BackgroundOn > 0.5 ? 1 : PersonAt(p));
    yuv = lerp(behind, yuv, person);
    float2 cbcr = yuv.yz;
    if (GradeOn > 0.5)
    {
        float3 c = Grade(yuv.x, cbcr, p);
        float y = dot(c, float3(0.2126, 0.7152, 0.0722));
        cbcr = (float2((c.b - y) / 1.8556, (c.r - y) / 1.5748) * 224 + 128) / 255;
    }
    return cbcr;
}

// Cb and Cr of a colour with premultiplied alpha, to be added to what shines through.
float2 LayerUV(float4 c)
{
    float y = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
    return (float2((c.b - y) / 1.8556, (c.r - y) / 1.5748) * 224 + 128 * c.a) / 255;
}

float2 PS_UV(VSOut i) : SV_Target
{
    float4 b = BadgeAt(i.uv), o = OverlayAt(i.uv);
    float2 cbcr = 0;
    [branch] if (o.a <= 0.999) cbcr = PictureUV(i);
    cbcr = cbcr * (1 - o.a) + LayerUV(o);
    return cbcr * (1 - b.a) + LayerUV(b);
}
)hlsl";

    struct ShrinkConstants
    {
        float uvScale[2]; // visible size / texture size
        float texel[2];   // 1 / texture size
        float size[2];    // of the small picture
        float pad[2];
    };

    // Averages 4 x 4 places per pixel, so that thin lines don't flicker in the small picture.
    // Colours of webcams: BT.601 to BT.709, both 16-235. Grey stays as it is.
    const char FixSource[] = R"hlsl(
Texture2D<float>  InY  : register(t0);
Texture2D<float2> InUV : register(t1);
SamplerState Linear : register(s0);
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

float PS_Y(VSOut v) : SV_Target
{
    float2 c = InUV.SampleLevel(Linear, v.uv, 0) - 128.0 / 255;
    return InY.Load(int3(v.pos.xy, 0)) - dot(c, float2(0.115550, 0.207938));
}

float2 PS_UV(VSOut v) : SV_Target
{
    float2 c = InUV.Load(int3(v.pos.xy, 0)) - 128.0 / 255;
    return float2(dot(c, float2(1.018640, 0.114618)), dot(c, float2(0.075049, 1.025327))) + 128.0 / 255;
}
)hlsl";

    const char ShrinkSource[] = R"hlsl(
Texture2D<float>  InY  : register(t0);
Texture2D<float2> InUV : register(t1);
SamplerState Linear : register(s0);
cbuffer Params : register(b0) { float2 UVScale; float2 Texel; float2 Size; float2 Pad; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

float2 Place(float2 uv, int i, int j, float2 size, float2 edge)
{
    return clamp((uv + (float2(i, j) - 1.5) / 4 / size) * UVScale, edge, UVScale - edge);
}

float PS_Y(VSOut v) : SV_Target
{
    float sum = 0;
    [unroll] for (int j = 0; j < 4; j++) [unroll] for (int i = 0; i < 4; i++)
        sum += InY.SampleLevel(Linear, Place(v.uv, i, j, Size, 0.5 * Texel), 0);
    return sum / 16;
}

float2 PS_UV(VSOut v) : SV_Target
{
    float2 sum = 0;
    [unroll] for (int j = 0; j < 4; j++) [unroll] for (int i = 0; i < 4; i++)
        sum += InUV.SampleLevel(Linear, Place(v.uv, i, j, Size / 2, Texel), 0);
    return sum / 16;
}
)hlsl";

    template <size_t N>
    HRESULT Compile(const char (&source)[N], const char* entry, const char* profile, ComPtr<ID3DBlob>& blob, const D3D_SHADER_MACRO* macros = nullptr)
    {
        ComPtr<ID3DBlob> errors;
        HRESULT hr = D3DCompile(source, N - 1, "VideoEffects", macros, nullptr,
                                entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors);
        if (FAILED(hr) && errors)
        {
            OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
        }
        return hr;
    }

    HRESULT CreateTexture(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT format, D3D11_USAGE usage,
                          UINT bind, UINT cpu, ComPtr<ID3D11Texture2D>& texture)
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = usage;
        desc.BindFlags = bind;
        desc.CPUAccessFlags = cpu;
        texture.Reset();
        return device->CreateTexture2D(&desc, nullptr, &texture);
    }
}

HRESULT VideoEffects::Initialize(GpuDevice* gpu, UINT outputWidth, UINT outputHeight)
{
    m_ready = false;
    m_gpu = gpu;
    if (!gpu || !gpu->Device()) return E_INVALIDARG;
    ID3D11Device* device = gpu->Device();
    m_outW = outputWidth;
    m_outH = outputHeight;

    ComPtr<ID3DBlob> vs, psY, psUV;
    HRESULT hr = Compile(ShaderSource, "VS", "vs_5_0", vs);
    if (SUCCEEDED(hr)) hr = Compile(ShaderSource, "PS_Y", "ps_5_0", psY);
    if (SUCCEEDED(hr)) hr = Compile(ShaderSource, "PS_UV", "ps_5_0", psUV);
    if (FAILED(hr)) return hr;

    hr = device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_vs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(psY->GetBufferPointer(), psY->GetBufferSize(), nullptr, &m_psY);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(psUV->GetBufferPointer(), psUV->GetBufferSize(), nullptr, &m_psUV);
    if (FAILED(hr)) return hr;

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device->CreateSamplerState(&sampler, &m_sampler);
    if (FAILED(hr)) return hr;

    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(Constants);
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device->CreateBuffer(&cb, nullptr, &m_constants);
    if (FAILED(hr)) return hr;

    hr = CreateOutputs(outputWidth, outputHeight);
    if (FAILED(hr)) return hr;

    m_ready = true;
    return S_OK;
}

HRESULT VideoEffects::CreateOutputs(UINT width, UINT height)
{
    ID3D11Device* device = m_gpu->Device();
    m_rtvY.Reset();
    m_rtvUV.Reset();
    HRESULT hr = CreateTexture(device, width, height, DXGI_FORMAT_R8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, m_outY);
    if (SUCCEEDED(hr)) hr = CreateTexture(device, width / 2, height / 2, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, m_outUV);
    if (SUCCEEDED(hr)) hr = CreateTexture(device, width, height, DXGI_FORMAT_R8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, m_readY);
    if (SUCCEEDED(hr)) hr = CreateTexture(device, width / 2, height / 2, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, m_readUV);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(m_outY.Get(), nullptr, &m_rtvY);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(m_outUV.Get(), nullptr, &m_rtvUV);
    if (FAILED(hr)) return hr;
    m_outW = width;
    m_outH = height;
    return S_OK;
}

HRESULT VideoEffects::SetOutputSize(UINT width, UINT height)
{
    if (!m_ready) return E_UNEXPECTED;
    if (width == m_outW && height == m_outH) return S_OK;
    HRESULT hr = CreateOutputs(width, height);
    if (FAILED(hr)) m_ready = false;
    return hr;
}

HRESULT VideoEffects::EnsureInput(UINT width, UINT height)
{
    if (m_input && width == m_inW && height == m_inH) return S_OK;
    ID3D11Device* device = m_gpu->Device();
    m_inputY.Reset();
    m_inputUV.Reset();
    m_inputUpload.Reset();
    m_fixedTargetY.Reset();
    m_fixedTargetUV.Reset();
    m_fixedY.Reset();
    m_fixedUV.Reset();

    HRESULT hr = CreateTexture(device, width, height, DXGI_FORMAT_NV12, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, m_input);
    if (FAILED(hr)) return hr;

    // NV12 plane views: luma as R8, interleaved chroma as R8G8 (half size).
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1;
    srv.Format = DXGI_FORMAT_R8_UNORM;
    hr = device->CreateShaderResourceView(m_input.Get(), &srv, &m_inputY);
    if (FAILED(hr)) return hr;
    srv.Format = DXGI_FORMAT_R8G8_UNORM;
    hr = device->CreateShaderResourceView(m_input.Get(), &srv, &m_inputUV);
    if (FAILED(hr)) return hr;

    m_inW = width;
    m_inH = height;
    return S_OK;
}

HRESULT VideoEffects::Upload(const DecodedFrame& frame)
{
    ID3D11DeviceContext* context = m_gpu->Context();
    if (frame.texture)
    {
        D3D11_TEXTURE2D_DESC desc{};
        frame.texture->GetDesc(&desc);
        HRESULT hr = EnsureInput(desc.Width, desc.Height);
        if (FAILED(hr)) return hr;
        context->CopySubresourceRegion(m_input.Get(), 0, 0, 0, 0, frame.texture, frame.subresource, nullptr);
        if (frame.bt601) return FixColors();
        m_sourceY = m_inputY;
        m_sourceUV = m_inputUV;
        return S_OK;
    }

    // Software-decoded frame: write it into an NV12 staging texture and copy that to the GPU.
    UINT w = (frame.width + 1) & ~1u, h = (frame.height + 1) & ~1u;
    HRESULT hr = EnsureInput(w, h);
    if (FAILED(hr)) return hr;
    if (!m_inputUpload)
    {
        hr = CreateTexture(m_gpu->Device(), w, h, DXGI_FORMAT_NV12, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_WRITE, m_inputUpload);
        if (FAILED(hr)) return hr;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(m_inputUpload.Get(), 0, D3D11_MAP_WRITE, 0, &mapped);
    if (FAILED(hr)) return hr;
    auto dst = static_cast<uint8_t*>(mapped.pData);
    for (UINT y = 0; y < frame.height; ++y)
        memcpy(dst + static_cast<size_t>(y) * mapped.RowPitch, frame.y + static_cast<LONG_PTR>(y) * frame.pitch, frame.width);
    uint8_t* dstUV = dst + static_cast<size_t>(mapped.RowPitch) * h;
    for (UINT y = 0; y < frame.height / 2; ++y)
        memcpy(dstUV + static_cast<size_t>(y) * mapped.RowPitch, frame.uv + static_cast<LONG_PTR>(y) * frame.pitch, frame.width);
    context->Unmap(m_inputUpload.Get(), 0);
    context->CopyResource(m_input.Get(), m_inputUpload.Get());
    m_sourceY = m_inputY;
    m_sourceUV = m_inputUV;
    return S_OK;
}

HRESULT VideoEffects::FixColors()
{
    ID3D11Device* device = m_gpu->Device();
    HRESULT hr = S_OK;
    if (!m_fixUV)
    {
        ComPtr<ID3DBlob> y, uv;
        hr = Compile(FixSource, "PS_Y", "ps_5_0", y);
        if (SUCCEEDED(hr)) hr = Compile(FixSource, "PS_UV", "ps_5_0", uv);
        if (SUCCEEDED(hr)) hr = device->CreatePixelShader(y->GetBufferPointer(), y->GetBufferSize(), nullptr, &m_fixY);
        if (SUCCEEDED(hr)) hr = device->CreatePixelShader(uv->GetBufferPointer(), uv->GetBufferSize(), nullptr, &m_fixUV);
    }
    if (SUCCEEDED(hr) && !m_fixedUV)
    {
        constexpr UINT Bind = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> y, uv;
        hr = CreateTexture(device, m_inW, m_inH, DXGI_FORMAT_R8_UNORM, D3D11_USAGE_DEFAULT, Bind, 0, y);
        if (SUCCEEDED(hr)) hr = CreateTexture(device, m_inW / 2, m_inH / 2, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_DEFAULT, Bind, 0, uv);
        if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(y.Get(), nullptr, &m_fixedTargetY);
        if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(uv.Get(), nullptr, &m_fixedTargetUV);
        if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(y.Get(), nullptr, &m_fixedY);
        if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(uv.Get(), nullptr, &m_fixedUV);
    }
    if (FAILED(hr)) return hr;

    ID3D11DeviceContext* context = m_gpu->Context();
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(nullptr);
    context->VSSetShader(m_vs.Get(), nullptr, 0);
    ID3D11ShaderResourceView* views[] = { m_inputY.Get(), m_inputUV.Get() };
    context->PSSetShaderResources(0, ARRAYSIZE(views), views);
    ID3D11SamplerState* samplers[] = { m_sampler.Get() };
    context->PSSetSamplers(0, 1, samplers);
    context->RSSetState(nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    context->OMSetDepthStencilState(nullptr, 0);
    auto draw = [&](ID3D11RenderTargetView* target, ID3D11PixelShader* shader, UINT width, UINT height) {
        D3D11_VIEWPORT viewport{ 0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1 };
        context->OMSetRenderTargets(1, &target, nullptr);
        context->RSSetViewports(1, &viewport);
        context->PSSetShader(shader, nullptr, 0);
        context->Draw(3, 0);
    };
    draw(m_fixedTargetY.Get(), m_fixY.Get(), m_inW, m_inH);
    draw(m_fixedTargetUV.Get(), m_fixUV.Get(), m_inW / 2, m_inH / 2);
    ID3D11RenderTargetView* none[] = { nullptr };
    context->OMSetRenderTargets(1, none, nullptr);
    ID3D11ShaderResourceView* noViews[ARRAYSIZE(views)] = {};
    context->PSSetShaderResources(0, ARRAYSIZE(noViews), noViews);
    m_sourceY = m_fixedY;
    m_sourceUV = m_fixedUV;
    return S_OK;
}

HRESULT VideoEffects::EnsureLut(const std::shared_ptr<const ColorLut>& lut)
{
    if (lut == m_lut) return S_OK;
    m_lutView.Reset();
    m_lut.reset();
    if (!lut) return S_OK;

    D3D11_TEXTURE3D_DESC desc{};
    desc.Width = desc.Height = desc.Depth = lut->size;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R16G16B16A16_UNORM;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = lut->rgba.data();
    data.SysMemPitch = lut->size * 4 * sizeof(uint16_t);
    data.SysMemSlicePitch = data.SysMemPitch * lut->size;
    ComPtr<ID3D11Texture3D> texture;
    HRESULT hr = m_gpu->Device()->CreateTexture3D(&desc, &data, &texture);
    if (SUCCEEDED(hr)) hr = m_gpu->Device()->CreateShaderResourceView(texture.Get(), nullptr, &m_lutView);
    if (SUCCEEDED(hr)) m_lut = lut;
    return hr;
}

HRESULT VideoEffects::EnsureBackground(const std::shared_ptr<const BackgroundImage>& image)
{
    if (image == m_background) return S_OK;
    m_backgroundView.Reset();
    m_background.reset();
    if (!image) return S_OK;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = image->width;
    desc.Height = image->height;
    desc.MipLevels = 0; // all of them: the picture can be larger than the output
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> texture;
    HRESULT hr = m_gpu->Device()->CreateTexture2D(&desc, nullptr, &texture);
    if (SUCCEEDED(hr)) hr = m_gpu->Device()->CreateShaderResourceView(texture.Get(), nullptr, &m_backgroundView);
    if (FAILED(hr)) return hr;
    m_gpu->Context()->UpdateSubresource(texture.Get(), 0, nullptr, image->bgra.data(), image->width * 4, 0);
    m_gpu->Context()->GenerateMips(m_backgroundView.Get());
    m_background = image;
    return S_OK;
}

HRESULT VideoEffects::EnsureOverlay(const OverlayImage* image)
{
    if ((image ? image->id : 0) == m_overlayId) return S_OK;
    if (!image)
    {
        m_overlayView.Reset();
        m_overlayTexture.Reset();
        m_overlayUpload.Reset();
        m_overlayId = 0;
        return S_OK;
    }

    // A clock or a moving picture changes often, so the textures stay as long as the size does.
    ComPtr<ID3D11Texture2D> texture = m_overlayTexture, upload = m_overlayUpload;
    ComPtr<ID3D11ShaderResourceView> view = m_overlayView;
    UINT first = 0, end = image->height;
    if (m_overlayId != 0 && m_overlayId == image->after) // the textures hold the picture it was compared with
    {
        first = image->firstRow;
        end = image->endRow;
    }
    else if (m_overlayId == 0 || m_overlayW != image->width || m_overlayH != image->height)
    {
        HRESULT hr = CreateTexture(m_gpu->Device(), image->width, image->height, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, texture);
        if (SUCCEEDED(hr)) hr = CreateTexture(m_gpu->Device(), image->width, image->height, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_WRITE, upload);
        if (SUCCEEDED(hr)) hr = m_gpu->Device()->CreateShaderResourceView(texture.Get(), nullptr, view.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = m_gpu->Context()->Map(upload.Get(), 0, D3D11_MAP_WRITE, 0, &mapped);
    if (FAILED(hr)) return hr;
    const size_t row = size_t(image->width) * 4;
    for (UINT y = first; y < end; ++y)
        memcpy(static_cast<uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch, &image->bgra[size_t(y) * image->width], row);
    m_gpu->Context()->Unmap(upload.Get(), 0);
    const D3D11_BOX rows{ 0, first, 0, image->width, end, 1 };
    m_gpu->Context()->CopySubresourceRegion(texture.Get(), 0, 0, first, 0, upload.Get(), 0, &rows);
    m_overlayTexture = std::move(texture);
    m_overlayUpload = std::move(upload);
    m_overlayView = std::move(view);
    m_overlayId = image->id;
    m_overlayW = image->width;
    m_overlayH = image->height;
    return S_OK;
}

bool VideoEffects::DrawFrame(const AnimatedFrame& frame)
{
    ID3D11Device* device = m_gpu->Device();
    ID3D11DeviceContext* context = m_gpu->Context();
    // Compiling takes up to a second, so it happens on another thread. The picture goes on without a frame meanwhile.
    if (m_frameCompiling.valid() && m_frameCompiling.wait_for(std::chrono::seconds(0)) == std::future_status::ready) m_framePixels = m_frameCompiling.get();
    if (m_frameStyle != frame.style && !m_frameCompiling.valid())
    {
        m_frameStyle = frame.style; // also when it fails: don't try again with every frame
        m_framePixels.Reset();
        try
        {
            m_frameCompiling = std::async(std::launch::async, [style = frame.style, keep = ComPtr<ID3D11Device>(device)] {
                const std::string number = std::to_string(style);
                const D3D_SHADER_MACRO macros[] = { { "STYLE", number.c_str() }, {} };
                ComPtr<ID3DBlob> code;
                ComPtr<ID3D11PixelShader> pixels;
                if (SUCCEEDED(Compile(AnimatedFrameSource, "PS_Frame", "ps_5_0", code, macros)))
                    keep->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &pixels);
                return pixels;
            });
        }
        catch (const std::system_error&) {} // no thread to be had
    }
    if (m_frameStyle != frame.style || !m_framePixels) return false;

    struct alignas(16) FrameConstants
    {
        float tint[3], time;
        float aspect, strength, wide, nameBar;
    };
    if (!m_frameConstants)
    {
        const CD3D11_BUFFER_DESC desc(sizeof(FrameConstants), D3D11_BIND_CONSTANT_BUFFER);
        if (FAILED(device->CreateBuffer(&desc, nullptr, &m_frameConstants))) return false;
    }
    // Glows and smoke don't get better with more pixels than this, only slower.
    const UINT height = std::min(m_outH, 1080u), width = m_outW * height / m_outH;
    if (!m_frameView || m_frameW != width || m_frameH != height)
    {
        m_frameTarget.Reset();
        m_frameView.Reset();
        HRESULT hr = CreateTexture(device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT,
                                   D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, m_frameTexture);
        if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(m_frameTexture.Get(), nullptr, &m_frameTarget);
        if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(m_frameTexture.Get(), nullptr, &m_frameView);
        if (FAILED(hr))
        {
            m_frameView.Reset();
            return false;
        }
        m_frameW = width;
        m_frameH = height;
    }

    FrameConstants c{};
    for (int i = 0; i < 3; ++i) c.tint[i] = std::clamp(frame.color[i], 0.0f, 1.0f);
    c.time = frame.time;
    c.aspect = static_cast<float>(m_outW) / m_outH;
    c.strength = std::clamp(frame.strength, 0.0f, 2.0f);
    c.wide = std::clamp(frame.size, 0.5f, 1.5f);
    c.nameBar = frame.nameBar ? 1.0f : 0.0f;
    context->UpdateSubresource(m_frameConstants.Get(), 0, nullptr, &c, 0, 0);

    const D3D11_VIEWPORT viewport{ 0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1 };
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(nullptr);
    context->VSSetShader(m_vs.Get(), nullptr, 0);
    context->PSSetShader(m_framePixels.Get(), nullptr, 0);
    context->PSSetConstantBuffers(0, 1, m_frameConstants.GetAddressOf());
    context->RSSetState(nullptr);
    context->RSSetViewports(1, &viewport);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    context->OMSetDepthStencilState(nullptr, 0);
    context->OMSetRenderTargets(1, m_frameTarget.GetAddressOf(), nullptr);
    context->Draw(3, 0);
    ID3D11RenderTargetView* none[] = { nullptr };
    context->OMSetRenderTargets(1, none, nullptr);
    return true;
}

HRESULT VideoEffects::UploadOutline(const Outline& outline)
{
    if (!m_outline || m_outlineW != outline.width || m_outlineH != outline.height)
    {
        m_outlineView.Reset();
        HRESULT hr = CreateTexture(m_gpu->Device(), outline.width, outline.height, DXGI_FORMAT_R8_UNORM, D3D11_USAGE_DYNAMIC,
                                   D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, m_outline);
        if (SUCCEEDED(hr)) hr = m_gpu->Device()->CreateShaderResourceView(m_outline.Get(), nullptr, &m_outlineView);
        if (FAILED(hr))
        {
            m_outline.Reset();
            return hr;
        }
        m_outlineW = outline.width;
        m_outlineH = outline.height;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = m_gpu->Context()->Map(m_outline.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) return hr;
    for (UINT y = 0; y < outline.height; ++y)
        memcpy(static_cast<uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch, outline.pixels.data() + size_t(y) * outline.width, outline.width);
    m_gpu->Context()->Unmap(m_outline.Get(), 0);
    return S_OK;
}

// Turns the flat outline into something round: blurred a little (heads, arms) and a lot (body).
HRESULT VideoEffects::UploadShape(const Outline& outline)
{
    constexpr int W = ShapeWidth, H = ShapeHeight;
    std::vector<float> flat(size_t(W) * H);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
    {
        const UINT x0 = x * outline.width / W, x1 = std::max((x + 1) * outline.width / W, x0 + 1);
        const UINT y0 = y * outline.height / H, y1 = std::max((y + 1) * outline.height / H, y0 + 1);
        uint32_t sum = 0;
        for (UINT v = y0; v < y1; ++v) for (UINT u = x0; u < x1; ++u) sum += outline.pixels[size_t(v) * outline.width + u];
        flat[size_t(y) * W + x] = sum / (255.0f * (x1 - x0) * (y1 - y0));
    }
    auto blur = [&](std::vector<float> picture, int radius) {
        std::vector<float> line(std::max(W, H));
        auto pass = [&](int lines, int length, int next, int step) {
            for (int l = 0; l < lines; ++l)
            {
                float* at = picture.data() + size_t(l) * next;
                for (int i = 0; i < length; ++i)
                {
                    float sum = 0;
                    for (int d = -radius; d <= radius; ++d) sum += at[size_t(std::clamp(i + d, 0, length - 1)) * step];
                    line[i] = sum / (2 * radius + 1);
                }
                for (int i = 0; i < length; ++i) at[size_t(i) * step] = line[i];
            }
        };
        for (int round = 0; round < 3; ++round)
        {
            pass(H, W, W, 1);
            pass(W, H, 1, W);
        }
        return picture;
    };
    const std::vector<float> fine = blur(flat, 2), wide = blur(flat, 5);

    const bool first = m_shape.size() != flat.size();
    if (first) m_shape.resize(flat.size());
    std::vector<uint16_t> pixels(flat.size());
    for (size_t i = 0; i < flat.size(); ++i)
    {
        const float height = 0.45f * fine[i] + 0.55f * wide[i];
        m_shape[i] = first ? height : m_shape[i] + (height - m_shape[i]) * 0.5f; // no flicker when the outline trembles
        pixels[i] = static_cast<uint16_t>(std::clamp(m_shape[i], 0.0f, 1.0f) * 65535);
    }

    if (!m_shapeView)
    {
        HRESULT hr = CreateTexture(m_gpu->Device(), W, H, DXGI_FORMAT_R16_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, m_shapeTexture);
        if (SUCCEEDED(hr)) hr = m_gpu->Device()->CreateShaderResourceView(m_shapeTexture.Get(), nullptr, &m_shapeView);
        if (FAILED(hr)) return hr;
    }
    m_gpu->Context()->UpdateSubresource(m_shapeTexture.Get(), 0, nullptr, pixels.data(), W * sizeof(uint16_t), 0);
    return S_OK;
}

// Draws the badge at the size this output needs, so its text stays sharp.
HRESULT VideoEffects::EnsureBadge()
{
    if (m_badgeFor == m_outH) return S_OK;
    m_badgeView.Reset();
    m_badgeFor = m_outH; // also when it fails: the picture matters more, don't retry every frame
    BadgeImage image = RenderBadge(m_outH / 10);
    if (image.bgra.empty()) return E_FAIL;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = m_badgeW = image.width;
    desc.Height = m_badgeH = image.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{ image.bgra.data(), image.width * 4, 0 };
    ComPtr<ID3D11Texture2D> texture;
    HRESULT hr = m_gpu->Device()->CreateTexture2D(&desc, &data, &texture);
    if (SUCCEEDED(hr)) hr = m_gpu->Device()->CreateShaderResourceView(texture.Get(), nullptr, &m_badgeView);
    return hr;
}

// Makes the blurred room and leaves it at t9. The constants and the input have to be set already.
HRESULT VideoEffects::DrawRoom(UINT width, UINT height, int strength)
{
    ID3D11Device* device = m_gpu->Device();
    HRESULT hr = S_OK;
    if (!m_roomConstants)
    {
        ComPtr<ID3DBlob> room, blur;
        hr = Compile(ShaderSource, "PS_Room", "ps_5_0", room);
        if (SUCCEEDED(hr)) hr = Compile(ShaderSource, "PS_Blur", "ps_5_0", blur);
        if (SUCCEEDED(hr)) hr = device->CreatePixelShader(room->GetBufferPointer(), room->GetBufferSize(), nullptr, &m_roomPixels);
        if (SUCCEEDED(hr)) hr = device->CreatePixelShader(blur->GetBufferPointer(), blur->GetBufferSize(), nullptr, &m_blurPixels);
        D3D11_BUFFER_DESC desc{ sizeof(RoomConstants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        if (SUCCEEDED(hr)) hr = device->CreateBuffer(&desc, nullptr, &m_roomConstants);
        if (FAILED(hr)) return hr;
    }
    const UINT h = std::clamp(height / 4, 2u, MaxRoomHeight), w = std::clamp(width * h / height, 2u, 2048u);
    if (!m_roomView[1] || w != m_roomW || h != m_roomH)
    {
        for (int i = 0; i < 2; ++i)
        {
            m_roomView[i].Reset();
            m_roomTarget[i].Reset();
        }
        for (int i = 0; i < 2; ++i)
        {
            ComPtr<ID3D11Texture2D> texture;
            hr = CreateTexture(device, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, texture);
            if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(texture.Get(), nullptr, &m_roomTarget[i]);
            if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(texture.Get(), nullptr, &m_roomView[i]);
            if (FAILED(hr)) return hr;
        }
        m_roomW = w;
        m_roomH = h;
    }

    ID3D11DeviceContext* context = m_gpu->Context();
    ID3D11Buffer* buffers[] = { m_roomConstants.Get() };
    context->PSSetConstantBuffers(1, 1, buffers);
    D3D11_VIEWPORT viewport{ 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
    context->RSSetViewports(1, &viewport);
    RoomConstants c{};
    c.size[0] = static_cast<float>(w);
    c.size[1] = static_cast<float>(h);
    c.sigma = (0.004f + 0.036f * std::clamp(strength, 1, 100) / 100) * static_cast<float>(h);
    auto draw = [&](ID3D11PixelShader* shader, ID3D11ShaderResourceView* from, ID3D11RenderTargetView* to, float stepX, float stepY) {
        c.step[0] = stepX;
        c.step[1] = stepY;
        context->UpdateSubresource(m_roomConstants.Get(), 0, nullptr, &c, 0, 0);
        ID3D11ShaderResourceView* none = nullptr;
        context->PSSetShaderResources(9, 1, &none);
        context->OMSetRenderTargets(1, &to, nullptr);
        context->PSSetShaderResources(9, 1, &from);
        context->PSSetShader(shader, nullptr, 0);
        context->Draw(3, 0);
    };
    draw(m_roomPixels.Get(), nullptr, m_roomTarget[0].Get(), 0, 0);
    draw(m_blurPixels.Get(), m_roomView[0].Get(), m_roomTarget[1].Get(), 1.0f / w, 0);
    draw(m_blurPixels.Get(), m_roomView[1].Get(), m_roomTarget[0].Get(), 0, 1.0f / h);
    ID3D11RenderTargetView* none[] = { nullptr };
    context->OMSetRenderTargets(1, none, nullptr);
    context->PSSetShaderResources(9, 1, m_roomView[0].GetAddressOf());
    return S_OK;
}

HRESULT VideoEffects::Process(const DecodedFrame& frame, const FrameParams& params, const OutputCallback& onOutput)
{
    if (!m_ready) return E_UNEXPECTED;
    if (frame.width < 2 || frame.height < 2) return E_INVALIDARG;
    ID3D11DeviceContext* context = m_gpu->Context();

    HRESULT hr = Upload(frame);
    if (SUCCEEDED(hr)) hr = EnsureLut(params.effects.lut);
    if (SUCCEEDED(hr)) hr = EnsureBackground(params.effects.background);
    if (FAILED(hr)) return hr;
    // The older overlay won't do: the new one may be there to cover the camera. The caller draws this frame
    // without the graphics card instead.
    hr = EnsureOverlay(params.effects.overlay.get());
    if (FAILED(hr)) return hr;

    Constants c{};
    c.overlayOn = m_overlayId != 0 ? 1.0f : 0.0f;
    c.frameOn = params.effects.frame.on() && DrawFrame(params.effects.frame) ? 1.0f : 0.0f;
    if (m_background)
    {
        c.backgroundOn = 1;
        c.backgroundLod = std::max(0.0f, std::log2(static_cast<float>(m_background->width) / m_outW));
    }
    const bool blur = params.effects.blur > 0 && !m_background;
    if (blur) c.backgroundOn = 2;
    const bool hiding = m_background || blur;
    const LightSettings& light = params.effects.light;
    const Outline* outline = params.outline;
    const bool found = (hiding || light.on()) && outline && outline->width > 0 && SUCCEEDED(UploadOutline(*outline));
    if (found) m_missedOutlines = 0;
    // The light would blink if it went out whenever the iPhone misses an outline, so it stays where it
    // was for a moment. Never do this with a background or blur: it has to hide the room.
    const bool keep = !found && light.on() && !hiding && !m_shape.empty() && m_missedOutlines++ < 15;
    if (found || keep)
    {
        c.hasOutline = 1;
        c.outlineTexel[0] = 1.0f / m_outlineW;
        c.outlineTexel[1] = 1.0f / m_outlineH;
        if (light.on() && (keep || SUCCEEDED(UploadShape(*outline))))
        {
            // Left and right are meant in the finished picture, so undo mirroring and turning.
            float side = light.direction == LightSettings::Left ? -0.80f : light.direction == LightSettings::Right ? 0.80f : 0.0f;
            float down = side == 0 ? -0.25f : -0.30f, front = side == 0 ? 0.97f : 0.52f;
            if (params.effects.mirror != params.effects.rotate180) side = -side;
            if (params.effects.rotate180) down = -down;
            const size_t count = params.hasFaceInfo ? std::min<size_t>(params.faces.size(), MaxFaces) : 0;
            const bool same = m_lightFaces.size() == count;
            m_lightFaces.resize(count);
            for (size_t i = 0; i < count; ++i)
            {
                const NormRect& now = params.faces[i];
                NormRect& f = m_lightFaces[i];
                if (!same || std::abs(f.cx() - now.cx()) > now.w || std::abs(f.cy() - now.cy()) > now.h) f = now;
                else
                {
                    f.x += (now.x - f.x) * 0.35f;
                    f.y += (now.y - f.y) * 0.35f;
                    f.w += (now.w - f.w) * 0.15f;
                    f.h += (now.h - f.h) * 0.15f;
                }
                c.lightFaces[i][0] = f.cx();
                c.lightFaces[i][1] = f.cy() - f.h * 0.05f;
                c.lightFaces[i][2] = std::max(f.w * 0.68f, 0.001f);
                c.lightFaces[i][3] = std::max(f.h * 0.85f, 0.001f);
            }
            c.lightFaceCount = static_cast<float>(count);
            c.lightDirection[0] = side;
            c.lightDirection[1] = down;
            c.lightDirection[2] = front;
            c.lightStrength = std::clamp(light.strength, 0.0f, 1.0f);
            const float w = std::clamp(light.warmth, -1.0f, 1.0f);
            const float r = w > 0 ? 1 + 0.30f * w : 1 + 0.28f * w, b = w > 0 ? 1 - 0.52f * w : 1 - 0.38f * w;
            const float luma = 0.2126f * r + 0.7152f + 0.0722f * b;
            c.lightColor[0] = r / luma;
            c.lightColor[1] = 1 / luma;
            c.lightColor[2] = b / luma;
        }
    }
    if (c.lightStrength <= 0)
    {
        m_shape.clear();
        m_lightFaces.clear();
    }
    c.crop[0] = params.crop.x;
    c.crop[1] = params.crop.y;
    c.crop[2] = params.crop.w;
    c.crop[3] = params.crop.h;

    // Fit the (cropped) input aspect into the output, letterboxing if it differs (e.g. portrait).
    float inAspect = static_cast<float>(frame.width) / frame.height;
    float outAspect = static_cast<float>(m_outW) / m_outH;
    float cw = 1, ch = 1;
    if (std::abs(inAspect - outAspect) > 0.01f)
    {
        if (inAspect > outAspect) ch = outAspect / inAspect;
        else cw = inAspect / outAspect;
    }
    c.content[0] = (1 - cw) / 2;
    c.content[1] = (1 - ch) / 2;
    c.content[2] = cw;
    c.content[3] = ch;

    c.inputSize[0] = static_cast<float>(frame.width);
    c.inputSize[1] = static_cast<float>(frame.height);
    c.uvScale[0] = static_cast<float>(frame.width) / m_inW;
    c.uvScale[1] = static_cast<float>(frame.height) / m_inH;
    c.texel[0] = 1.0f / m_inW;
    c.texel[1] = 1.0f / m_inH;

    // Rotating 180 degrees = flipping both axes; mirror flips X (again).
    c.flip[0] = (params.effects.mirror != params.effects.rotate180) ? 1.0f : 0.0f;
    c.flip[1] = params.effects.rotate180 ? 1.0f : 0.0f;
    c.redness = std::clamp(params.effects.redness, 0.0f, 1.0f);
    c.smoothing = std::clamp(params.effects.smoothing, 0.0f, 1.0f);

    const ColorSettings& color = params.effects.color;
    c.lutStrength = m_lut ? std::clamp(color.strength, 0.0f, 1.0f) : 0.0f;
    c.lutSize = m_lut ? static_cast<float>(m_lut->size) : 2.0f;
    c.contrast = std::clamp(color.contrast, -1.0f, 1.0f);
    c.saturation = std::clamp(color.saturation, -1.0f, 1.0f);
    c.vignette = std::clamp(color.vignette, 0.0f, 1.0f);
    c.gradeOn = c.lutStrength > 0 || c.contrast != 0 || c.saturation != 0 || c.vignette > 0 ? 1.0f : 0.0f;

    if (params.effects.badge) EnsureBadge();
    if (params.effects.badge && m_badgeView)
    {
        // Bottom right, on even pixels: video apps show names in the bottom left.
        UINT margin = (m_outH * 4 / 100) & ~1u;
        c.badge[0] = static_cast<float>(m_outW - margin - m_badgeW) / m_outW;
        c.badge[1] = static_cast<float>(m_outH - margin - m_badgeH) / m_outH;
        c.badge[2] = static_cast<float>(m_badgeW) / m_outW;
        c.badge[3] = static_cast<float>(m_badgeH) / m_outH;
    }

    if (!params.hasFaceInfo)
    {
        c.faceCount = -1;
    }
    else
    {
        c.faceCount = static_cast<int>(std::min<size_t>(params.faces.size(), MaxFaces));
        for (int i = 0; i < c.faceCount; ++i)
        {
            const NormRect& f = params.faces[i];
            // Enlarge the detection box (eyebrows..chin) to cover forehead, cheeks and jaw.
            c.faces[i][0] = f.cx();
            c.faces[i][1] = f.cy() - f.h * 0.08f;
            c.faces[i][2] = f.w * 0.9f;
            c.faces[i][3] = f.h * 1.0f;
        }
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(m_constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) return hr;
    memcpy(mapped.pData, &c, sizeof(c));
    context->Unmap(m_constants.Get(), 0);

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(nullptr);
    context->VSSetShader(m_vs.Get(), nullptr, 0);
    ID3D11Buffer* buffers[] = { m_constants.Get() };
    context->PSSetConstantBuffers(0, 1, buffers);
    ID3D11ShaderResourceView* views[] = { m_sourceY.Get(), m_sourceUV.Get(), m_lutView.Get(), m_badgeView.Get(),
                                          m_backgroundView.Get(), m_outlineView.Get(), m_shapeView.Get(), m_overlayView.Get(), m_frameView.Get(), nullptr };
    context->PSSetShaderResources(0, ARRAYSIZE(views), views);
    ID3D11SamplerState* samplers[] = { m_sampler.Get() };
    context->PSSetSamplers(0, 1, samplers);
    context->RSSetState(nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    context->OMSetDepthStencilState(nullptr, 0);

    if (blur)
    {
        hr = DrawRoom(frame.width, frame.height, params.effects.blur);
        if (FAILED(hr)) return hr; // the caller has to hide the room in another way
    }

    D3D11_VIEWPORT viewport{ 0, 0, static_cast<float>(m_outW), static_cast<float>(m_outH), 0, 1 };
    ID3D11RenderTargetView* rtvY[] = { m_rtvY.Get() };
    context->OMSetRenderTargets(1, rtvY, nullptr);
    context->RSSetViewports(1, &viewport);
    context->PSSetShader(m_psY.Get(), nullptr, 0);
    context->Draw(3, 0);

    viewport.Width = static_cast<float>(m_outW / 2);
    viewport.Height = static_cast<float>(m_outH / 2);
    ID3D11RenderTargetView* rtvUV[] = { m_rtvUV.Get() };
    context->OMSetRenderTargets(1, rtvUV, nullptr);
    context->RSSetViewports(1, &viewport);
    context->PSSetShader(m_psUV.Get(), nullptr, 0);
    context->Draw(3, 0);

    ID3D11RenderTargetView* none[] = { nullptr };
    context->OMSetRenderTargets(1, none, nullptr);
    ID3D11ShaderResourceView* noViews[ARRAYSIZE(views)] = {};
    context->PSSetShaderResources(0, ARRAYSIZE(noViews), noViews);

    context->CopyResource(m_readY.Get(), m_outY.Get());
    context->CopyResource(m_readUV.Get(), m_outUV.Get());

    D3D11_MAPPED_SUBRESOURCE y{}, uv{};
    hr = context->Map(m_readY.Get(), 0, D3D11_MAP_READ, 0, &y);
    if (FAILED(hr)) return hr;
    hr = context->Map(m_readUV.Get(), 0, D3D11_MAP_READ, 0, &uv);
    if (FAILED(hr))
    {
        context->Unmap(m_readY.Get(), 0);
        return hr;
    }
    onOutput(static_cast<const uint8_t*>(y.pData), y.RowPitch, static_cast<const uint8_t*>(uv.pData), uv.RowPitch);
    context->Unmap(m_readUV.Get(), 0);
    context->Unmap(m_readY.Get(), 0);
    return S_OK;
}

HRESULT VideoEffects::EnsureSmall(UINT w, UINT h, Small*& result)
{
    for (const auto& s : m_smalls)
    {
        if (s->w != w || s->h != h) continue;
        result = s.get();
        return S_OK;
    }
    ID3D11Device* device = m_gpu->Device();
    HRESULT hr = S_OK;
    if (!m_shrinkConstants)
    {
        ComPtr<ID3DBlob> y, uv;
        hr = Compile(ShrinkSource, "PS_Y", "ps_5_0", y);
        if (SUCCEEDED(hr)) hr = Compile(ShrinkSource, "PS_UV", "ps_5_0", uv);
        if (SUCCEEDED(hr)) hr = device->CreatePixelShader(y->GetBufferPointer(), y->GetBufferSize(), nullptr, &m_shrinkY);
        if (SUCCEEDED(hr)) hr = device->CreatePixelShader(uv->GetBufferPointer(), uv->GetBufferSize(), nullptr, &m_shrinkUV);
        D3D11_BUFFER_DESC desc{ sizeof(ShrinkConstants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        if (SUCCEEDED(hr)) hr = device->CreateBuffer(&desc, nullptr, &m_shrinkConstants);
        if (FAILED(hr)) return hr;
    }
    auto s = std::make_unique<Small>();
    s->w = w;
    s->h = h;
    hr = CreateTexture(device, w, h, DXGI_FORMAT_R8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, s->y);
    if (SUCCEEDED(hr)) hr = CreateTexture(device, w / 2, h / 2, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, s->uv);
    if (SUCCEEDED(hr)) hr = CreateTexture(device, w, h, DXGI_FORMAT_R8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, s->readY);
    if (SUCCEEDED(hr)) hr = CreateTexture(device, w / 2, h / 2, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, s->readUV);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(s->y.Get(), nullptr, &s->targetY);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(s->uv.Get(), nullptr, &s->targetUV);
    if (FAILED(hr)) return hr;
    result = s.get();
    m_smalls.push_back(std::move(s));
    return S_OK;
}

HRESULT VideoEffects::ReadSmall(const DecodedFrame& frame, UINT w, UINT h, std::vector<uint8_t>& nv12)
{
    nv12.clear();
    if (!m_ready) return E_UNEXPECTED;
    if (frame.width < 2 || frame.height < 2 || w < 2 || h < 2 || w % 2 || h % 2) return E_INVALIDARG;
    Small* s = nullptr;
    HRESULT hr = Upload(frame);
    if (SUCCEEDED(hr)) hr = EnsureSmall(w, h, s);
    if (FAILED(hr)) return hr;

    ID3D11DeviceContext* context = m_gpu->Context();
    ShrinkConstants c{};
    c.uvScale[0] = static_cast<float>(frame.width) / m_inW;
    c.uvScale[1] = static_cast<float>(frame.height) / m_inH;
    c.texel[0] = 1.0f / m_inW;
    c.texel[1] = 1.0f / m_inH;
    c.size[0] = static_cast<float>(w);
    c.size[1] = static_cast<float>(h);
    context->UpdateSubresource(m_shrinkConstants.Get(), 0, nullptr, &c, 0, 0);

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(nullptr);
    context->VSSetShader(m_vs.Get(), nullptr, 0);
    ID3D11Buffer* buffers[] = { m_shrinkConstants.Get() };
    context->PSSetConstantBuffers(0, 1, buffers);
    ID3D11ShaderResourceView* views[] = { m_sourceY.Get(), m_sourceUV.Get() };
    context->PSSetShaderResources(0, ARRAYSIZE(views), views);
    ID3D11SamplerState* samplers[] = { m_sampler.Get() };
    context->PSSetSamplers(0, 1, samplers);
    context->RSSetState(nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    context->OMSetDepthStencilState(nullptr, 0);
    auto draw = [&](ID3D11RenderTargetView* target, ID3D11PixelShader* shader, UINT width, UINT height) {
        D3D11_VIEWPORT viewport{ 0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1 };
        context->OMSetRenderTargets(1, &target, nullptr);
        context->RSSetViewports(1, &viewport);
        context->PSSetShader(shader, nullptr, 0);
        context->Draw(3, 0);
    };
    draw(s->targetY.Get(), m_shrinkY.Get(), w, h);
    draw(s->targetUV.Get(), m_shrinkUV.Get(), w / 2, h / 2);
    ID3D11RenderTargetView* none[] = { nullptr };
    context->OMSetRenderTargets(1, none, nullptr);
    ID3D11ShaderResourceView* noViews[ARRAYSIZE(views)] = {};
    context->PSSetShaderResources(0, ARRAYSIZE(noViews), noViews);
    context->CopyResource(s->readY.Get(), s->y.Get());
    context->CopyResource(s->readUV.Get(), s->uv.Get());

    std::vector<uint8_t> pixels(size_t(w) * h * 3 / 2);
    auto read = [&](ID3D11Texture2D* texture, uint8_t* to, UINT rows) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT result = context->Map(texture, 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(result)) return result;
        for (UINT y = 0; y < rows; ++y) memcpy(to + size_t(y) * w, static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch, w);
        context->Unmap(texture, 0);
        return S_OK;
    };
    hr = read(s->readY.Get(), pixels.data(), h);
    if (SUCCEEDED(hr)) hr = read(s->readUV.Get(), pixels.data() + size_t(w) * h, h / 2);
    if (SUCCEEDED(hr)) nv12 = std::move(pixels);
    return hr;
}
