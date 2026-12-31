#pragma once

// A moving frame around the picture (fire, neon, lightning...), drawn by the graphics card.
struct AnimatedFrame
{
    enum Style : int { Off = 0, Hellfire, Magma, NeonTube, NeonWaves, Storm, BlackSmoke, Cyber, Galaxy, RedOps, Toxic, Count };
    int style = Off;
    float strength = 1; // 0.2..1.5: how bright it glows
    float size = 1;     // 0.5..1.5: how wide the frame is
    float color[3] = { 1, 1, 1 };
    bool nameBar = false; // a bar at the bottom, for a name the app writes on it
    float time = 0;       // seconds, already multiplied by the speed
    bool on() const { return style > Off && style < Count; }
};

// Shader model 5, compiled once for every style with STYLE set to its number. The result has premultiplied
// alpha and never adds more light than it takes away, so the finished picture can't burn out.
inline constexpr char AnimatedFrameSource[] = R"hlsl(
cbuffer FrameParams : register(b0)
{
    float3 Tint;
    float  Time;
    float  Aspect;
    float  Strength;
    float  Wide;
    float  NameBar;
};

float Hash(float2 p)
{
    float3 q = frac(p.xyx * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

float Noise(float2 p)
{
    float2 i = floor(p), f = p - i;
    f = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x), lerp(Hash(i + float2(0, 1)), Hash(i + 1), f.x), f.y);
}

float Clouds(float2 p)
{
    float v = 0, a = 0.5;
    [unroll] for (int i = 0; i < 5; i++)
    {
        v += a * Noise(p);
        p = float2(1.6 * p.x - 1.2 * p.y, 1.2 * p.x + 1.6 * p.y) + 7.3;
        a *= 0.5;
    }
    return v;
}

// Heat of a flame. along: position on the edge it burns on; h: height above it, 1 = as high as flames get.
float Fire(float along, float h, float seed)
{
    [branch] if (h > 2.1) return 0; // no flame gets this high
    float2 q = float2(along * 4.2 + seed, h * 1.5 - Time * 1.25);
    q.x += (Noise(float2(along * 3 + seed, h * 2.2 - Time * 0.9)) - 0.5) * 1.3 * h;
    float tall = 0.55 + 0.75 * Noise(float2(along * 2.3 + seed, Time * 0.45));
    float heat = saturate(Clouds(q) * 2.3 - 0.40 - h / tall * 0.95);
    return heat * smoothstep(0, 0.12, heat);
}

float3 Glow(float h)
{
    return Tint * float3(1, 0.8, 0.8) * pow(h, 1.35) * 1.75 + (Tint * 0.5 + float3(0.5, 0.42, 0.12) * Tint.r) * pow(h, 3.2) * 0.8 + pow(h, 6) * 0.22;
}

// Distance to a box with its corners cut off, and to one with round corners.
float CutBox(float2 p, float2 b, float cut)
{
    float2 q = abs(p) - b;
    return max(max(q.x, q.y), (q.x + q.y + cut) * 0.7071);
}
float RoundBox(float2 p, float2 b, float r)
{
    float2 q = abs(p) - b + r;
    return length(max(q, 0)) + min(max(q.x, q.y), 0) - r;
}

// A light with a tail that runs along x, once per 1.
float Comet(float x, float n)
{
    x = frac(x);
    return pow(x, n) * smoothstep(1, 0.94, x) * 1.3;
}

float4 PS_Frame(float4 pos : SV_Position, float2 outUV : TEXCOORD0) : SV_Target
{
    const float2 uv = float2(outUV.x, 1 - outUV.y); // up is up
    const float2 p = float2(uv.x * Aspect, uv.y), middle = float2(Aspect, 1) * 0.5, c = p - middle;
    const float margin = 0.062 * Wide;
    // d < 0 is the window the camera shows through, d = 0 its edge. The bar for the name cuts into it.
    const float bar = NameBar > 0.5 ? max(abs(c.x) - 0.40 * (0.6 + 0.4 * Wide) + (uv.y - margin) * 0.8, uv.y - margin - 0.085) : 9;
    const float d = max(CutBox(c, middle - margin, (STYLE == 6 ? 0.05 : 0.13) * Wide), -bar);
    if (d < -0.31) return 0; // nothing reaches this far, and most of the picture is here

    const float edge = smoothstep(0.0045, 0.0015, abs(d));
    const float halo = 0.0065 / (abs(d) + 0.008) * exp(-abs(d) * 24);
    const float around = atan2(c.y * 2, c.x * 2 / Aspect) / 6.2831853; // -0.5..0.5, once round the picture
    const float inBar = smoothstep(0.004, -0.012, bar);
    float a = smoothstep(-0.0022, 0.0022, d); // how much of the picture is hidden
    float3 g = 0;                             // light

#if STYLE == 1 // Hellfire: flames over black
    float low = Fire(p.x, (uv.y + 0.01) / 0.30, 0), top = Fire(p.x, (1 - uv.y) / 0.10, 37);
    float left = Fire(uv.y - Time * 0.35, p.x / 0.13, 11), right = Fire(uv.y - Time * 0.35, (Aspect - p.x) / 0.13, 23);
    float h = max(max(low, top * 0.8), max(left, right) * 0.9) * (1 - inBar * 0.82);
    g = Glow(h) + Tint * (edge * 1.1 + halo * 0.28);
    a = max(a, smoothstep(0.1, 0.8, h) * 0.75);

#elif STYLE == 2 // Magma: glowing cracks in black rock
    float2 q = p * 5 + (Noise(p * 3 + Time * 0.12) - 0.5) * 1.2;
    float n = Noise(q) * 0.65 + Noise(q * 2.3 + 4) * 0.35, crack = pow(saturate(1 - abs(n * 2 - 1)), 9);
    float pulse = 0.55 + 0.45 * Noise(p * 2.5 - Time * 0.5);
    g = (Glow(crack * pulse) * 1.1 + Tint * 0.10 * Clouds(p * 9)) * a + Tint * (edge * 1.2 + halo * 0.3) * (0.7 + 0.3 * pulse);

#elif STYLE == 3 // Neon tube: two colours, and a light that runs round it
    float t = max(RoundBox(c, middle - 0.075 * Wide, 0.02), -bar);
    float3 color = lerp(Tint, float3(0.03, 0.72, 1), smoothstep(0.2, 0.8, 0.5 + 0.5 * sin(around * 6.2831853 + Time * 0.7)));
    float run = Comet(around * 2 - Time * 0.22, 6), hum = 0.9 + 0.1 * sin(Time * 9) * Noise(float2(Time * 2, 1));
    float tube = smoothstep(0.0085, 0.004, abs(t)), core = smoothstep(0.0045, 0.001, abs(t));
    g = (color * tube * 1.6 + core * (0.55 + run)
        + color * (0.014 / (abs(t) + 0.012)) * (0.55 * exp(-abs(t) * 5) * smoothstep(-0.31, -0.2, t) + run * 1.3 * exp(-abs(t) * 26))) * hum;
    a = smoothstep(-0.003, 0.003, t) * 0.9;

#elif STYLE == 4 // Neon waves: layered lines that breathe
    [unroll] for (int i = 0; i < 5; i++)
    {
        float k = around * 6.2831853;
        float wave = (sin(k * 3 + Time * 0.8 + i * 0.7) + sin(k * 5 - Time * 1.1 + i * 1.1)) * 0.009 * Wide
                   + (Noise(c * 5 + i * 0.35 + Time * 0.3) - 0.5) * 0.035 * Wide;
        float l = max(CutBox(c, middle - (0.022 + 0.020 * i) * Wide, 0.05) + wave, -bar - 0.016 * (4 - i));
        float3 color = lerp(Tint, float3(0.05, 0.7, 1), 0.5 + 0.5 * sin(k + i * 0.9 + Time * 0.5));
        float run = Comet(around * 2 + i * 0.23 - Time * (0.16 + i * 0.03), 9);
        g += color * (smoothstep(0.0045, 0.001, abs(l)) * (0.75 + run * 1.8) + 0.0022 / (abs(l) + 0.006) * smoothstep(-0.3, -0.15, l))
           + smoothstep(0.003, 0, abs(l)) * run;
        a = smoothstep(-0.002, 0.002, l) * 0.93; // the innermost line, which is the last one, counts
    }

#elif STYLE == 5 // Storm: lightning
    float sum = 0;
    [unroll] for (int i = 0; i < 3; i++)
    {
        float jump = (Clouds(p * (6 + i * 3) + float2(Time * (1.3 + i), -Time * 1.7) + i * 9) - 0.48) * (0.05 + 0.02 * i)
                   + (Noise(p * 38 + floor(Time * 14) * 3.7 + i) - 0.5) * 0.010;
        sum += 0.0030 / (abs(d + jump) + 0.0016) * (0.4 + 0.6 * Noise(float2(Time * 4 + i * 8, around * 14)));
    }
    sum = min(sum, 3) * smoothstep(-0.3, -0.12, d);
    g = Tint * (sum * 0.75 + edge * 0.4) + smoothstep(0.9, 2.6, sum) * 0.9;

#elif STYLE == 6 // Black smoke
    float s = Time * 0.14;
    float2 q = p * 2.4, w = float2(Clouds(q + float2(s, -s)), Clouds(q + float2(-s, 4)));
    float smoke = smoothstep(0.32, 0.72, Clouds(q + w * 2 + float2(s, -s * 1.6))), spill = smoothstep(-0.17, 0, d);
    g = Tint * smoke * (a * 0.34 + (1 - a) * 0.22) * spill * (1 - inBar * 0.7) + Tint * edge * 0.35;
    a = max(a, spill * (0.35 + 0.55 * smoke) * (1 - a));

#elif STYLE == 7 // Cyber: sliding stripes and small glitches
    float stripe = smoothstep(0.42, 0.46, abs(frac((p.x - p.y) * 9 - Time * 0.5) - 0.5));
    float zone = smoothstep(0.50, 0.52, Noise(float2(around * 22, floor(Time * 1.5)))), tick = floor(Time * 12);
    float glitch = step(0.93, Hash(float2(floor(uv.y * 46), tick))) * step(0.6, Hash(float2(floor(uv.x * 14), tick + 3)));
    g = Tint * (edge * 1.4 + halo * 0.2 + a * (stripe * 0.75 * step(0.012, d) + glitch * 0.8 + 0.05 * (0.5 + 0.5 * sin(uv.y * 700))))
      + float3(0, 0.9, 1) * smoothstep(0.003, 0.001, abs(d - 0.012)) * zone * 1.3;

#elif STYLE == 8 // Galaxy
    float s = Time * 0.05, n = Clouds(p * 2.6 + float2(s, -s) + Clouds(p * 3 - s) * 1.6);
    g = Tint * n * n * 1.7 + float3(0.05, 0.25, 0.9) * pow(Clouds(p * 3.2 + 8 - s), 3) * 2;
    [unroll] for (int i = 0; i < 3; i++)
    {
        float2 q = p * (26 + i * 17) + float2(Time * (0.25 + i * 0.1), 0), cell = floor(q);
        float b = Hash(cell + i * 7);
        g += smoothstep(0.13, 0, length(q - cell - 0.3 - 0.4 * float2(b, Hash(cell + 3)))) * step(0.72, b)
           * (0.45 + 0.55 * sin(Time * (1.5 + b * 4) + b * 50)) * 1.2;
    }
    g = max(g, 0) * a + Tint * (edge * 1.2 + halo * 0.3);

#elif STYLE == 9 // Red ops: armoured corners, a light that sweeps round, sparks
    float2 k = abs(c) - middle + margin;
    float corner = step(-0.20, k.x) * step(-0.20, k.y), sweep = Comet(around * 2 - Time * 0.25, 10);
    float plate = corner * smoothstep(0.002, -0.002, abs(d - 0.016) - 0.012), seam = smoothstep(0.003, 0.001, abs(d - 0.040 * Wide));
    float teeth = step(0.5, frac(around * 60)) * step(abs(d - 0.024), 0.005) * (1 - corner);
    float slab = 0.03 + 0.04 * step(0.5, frac((p.x + p.y) * 26));
    g = Tint * (edge * (1 + sweep * 2) + halo * (0.18 + sweep * 0.9) + plate * (0.85 + 0.4 * sin(Time * 2)) + seam * 0.3
              + teeth * (0.12 + sweep * 2) + a * slab) + float3(1, 0.6, 0.5) * edge * sweep;
    [unroll] for (int i = 0; i < 3; i++)
    {
        float2 q = p * (7 + i * 4) + float2(sin(Time + i * 2 + p.y * 5) * 0.3, -Time * (1.5 + i * 0.4)), cell = floor(q);
        float r = Hash(cell + i * 9);
        float2 at = q - cell - 0.25 - 0.5 * float2(r, Hash(cell + 4));
        g += (Tint + 0.25) * smoothstep(0.07, 0, length(at * float2(1, 0.6))) * step(0.55, r) * smoothstep(-0.2, 0, d) * 1.6;
    }

#elif STYLE == 10 // Toxic: brackets that pulse, and rising gas
    float2 k = abs(c) - middle + margin;
    float corner = step(-0.16, k.x) * step(-0.16, k.y), side = step(abs(c.y), 0.11) + step(abs(c.x), 0.16) * step(0, c.y);
    float pulse = 0.65 + 0.35 * sin(Time * 2.4 + around * 12), odd = floor(p.x * 22) % 2;
    float bricks = smoothstep(0.42, 0.5, max(abs(frac(p.x * 22) - 0.5), abs(frac(p.y * 22 + 0.5 * odd) - 0.5)));
    float s = Time * 0.16;
    float2 q = p * 2.6;
    float gas = smoothstep(0.36, 0.74, Clouds(q + Clouds(q + float2(s, -s)) * 2 + float2(0, -s * 3))) * smoothstep(-0.2, 0, d) * (1 - 0.6 * uv.y);
    g = Tint * (edge * (0.45 + corner * 1.4 * pulse + side * 1.2) + halo * (0.12 + corner * 0.45 * pulse + side * 0.4)
              + corner * smoothstep(0.002, -0.002, abs(d - 0.018) - 0.006) * pulse * 1.3 + bricks * a * 0.14 + gas * (0.38 + 0.3 * a));
    a = max(a, gas * 0.4 * (1 - a));
#endif

    g *= 1 - 0.75 * smoothstep(-0.006, -0.02, bar); // keeps the name easy to read
    g = 1 - exp(-max(g, 0) * Strength * 1.25);      // glows roll off instead of burning out
    return float4(g, 1 - (1 - a) * (1 - max(g.r, max(g.g, g.b))));
}
)hlsl";
