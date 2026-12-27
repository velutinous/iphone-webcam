#include "Badge.h"

#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Gdiplus { using std::min; using std::max; } // the headers need them with NOMINMAX
#include <gdiplus.h>

namespace
{
    using namespace Gdiplus;

    void AddRoundedRect(GraphicsPath& path, RectF r, float radius)
    {
        float d = radius * 2;
        path.AddArc(r.X, r.Y, d, d, 180, 90);
        path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
        path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
        path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
        path.CloseFigure();
    }

    // All sizes are for a badge 100 units high.
    BadgeImage Draw(uint32_t height)
    {
        BadgeImage image;
        const float scale = height / 100.0f;
        const float textLeft = 94, rightPadding = 22;
        // Bold and solid white: thin or see-through letters smear when video apps compress the picture.
        FontFamily bold(L"Segoe UI"), semibold(L"Segoe UI Semibold");
        if (!bold.IsAvailable() || !semibold.IsAvailable()) return image;
        Font title(&bold, 38, FontStyleBold, UnitPixel), detail(&semibold, 19, FontStyleRegular, UnitPixel);
        const wchar_t* titleText = L"Velvet";
        const wchar_t* detailText = L"Free iPhone webcam";
        const wchar_t* authorText = L"Made by Luca";

        Bitmap probe(1, 1, PixelFormat32bppPARGB);
        Graphics measure(&probe);
        RectF a, b, c;
        const StringFormat* format = StringFormat::GenericTypographic();
        measure.MeasureString(titleText, -1, &title, PointF(0, 0), format, &a);
        measure.MeasureString(detailText, -1, &detail, PointF(0, 0), format, &b);
        measure.MeasureString(authorText, -1, &detail, PointF(0, 0), format, &c);
        const float width = textLeft + std::max({ a.Width, b.Width, c.Width }) + rightPadding;

        image.height = height;
        image.width = (static_cast<uint32_t>(std::ceil(width * scale)) + 1) & ~1u;
        Bitmap bitmap(image.width, image.height, PixelFormat32bppPARGB);
        {
            Graphics g(&bitmap);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            g.ScaleTransform(scale, scale);

            GraphicsPath back;
            AddRoundedRect(back, RectF(0, 0, image.width / scale, 100), 26);
            SolidBrush backBrush(Color(235, 22, 10, 15));
            g.FillPath(&backBrush, &back);

            // The logo, drawn on a 150-unit grid like the app icon.
            GraphicsState state = g.Save();
            g.TranslateTransform(15, 17);
            g.ScaleTransform(66 / 150.0f, 66 / 150.0f);
            GraphicsPath tile;
            AddRoundedRect(tile, RectF(0, 0, 150, 150), 34);
            SolidBrush plum(Color(255, 0x7A, 0x24, 0x42)), peach(Color(255, 0xF0, 0x99, 0x7B));
            g.FillPath(&plum, &tile);
            Pen pen(Color(255, 0xFB, 0xEA, 0xF0), 20);
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            pen.SetLineJoin(LineJoinRound);
            PointF v[] = { PointF(34, 42), PointF(75, 116), PointF(116, 42) };
            g.DrawLines(&pen, v, 3);
            g.FillEllipse(&peach, 60, 33, 30, 30);
            g.Restore(state);

            SolidBrush white(Color(255, 255, 255, 255));
            g.DrawString(titleText, -1, &title, PointF(textLeft, -2), format, &white);
            g.DrawString(detailText, -1, &detail, PointF(textLeft + 1, 44), format, &white);
            g.DrawString(authorText, -1, &detail, PointF(textLeft + 1, 67), format, &white);
        }

        BitmapData data{};
        Rect all(0, 0, image.width, image.height);
        if (bitmap.LockBits(&all, ImageLockModeRead, PixelFormat32bppPARGB, &data) != Ok) return {};
        image.bgra.resize(static_cast<size_t>(image.width) * image.height);
        for (uint32_t y = 0; y < image.height; ++y)
            memcpy(&image.bgra[static_cast<size_t>(y) * image.width], static_cast<const uint8_t*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride, image.width * 4);
        bitmap.UnlockBits(&data);
        return image;
    }
}

BadgeImage RenderBadge(uint32_t height)
{
    if (height < 8) return {};
    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &input, nullptr) != Ok) return {};
    BadgeImage image = Draw(height & ~1u);
    GdiplusShutdown(token);
    if (image.bgra.empty()) return {};
    return image;
}
