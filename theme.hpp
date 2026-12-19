#pragma once

#include <windows.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <memory>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace theme {
inline constexpr COLORREF Page = RGB(249, 248, 252);
inline constexpr COLORREF White = RGB(255, 255, 255);
inline constexpr COLORREF Ink = RGB(38, 29, 57);
inline constexpr COLORREF Muted = RGB(94, 85, 110);
inline constexpr COLORREF Violet = RGB(101, 69, 190);
inline constexpr COLORREF Deep = RGB(79, 51, 160);
inline constexpr COLORREF Soft = RGB(238, 233, 255);
inline constexpr COLORREF Input = RGB(246, 243, 252);
inline constexpr COLORREF Line = RGB(221, 212, 239);
inline constexpr COLORREF Rose = RGB(150, 51, 99);
inline constexpr COLORREF Pink = RGB(252, 237, 245);
inline constexpr COLORREF Green = RGB(26, 107, 71);
inline constexpr COLORREF Mint = RGB(228, 248, 238);
inline constexpr COLORREF Error = RGB(151, 53, 65);
inline constexpr COLORREF Incorrect = RGB(163, 33, 67);

enum class Text { Caption, Body, Strong, Heading, Title, Compact, Small };

struct Assets {
    ULONG_PTR token{};
    std::array<HFONT, 7> fonts{};
    double scale = 0;
    HBRUSH field = CreateSolidBrush(Input);

    IStream* scene_stream = nullptr;
    std::unique_ptr<Gdiplus::Image> scene;

    Assets() {
        Gdiplus::GdiplusStartupInput config;
        if (Gdiplus::GdiplusStartup(&token, &config, nullptr) != Gdiplus::Ok)
            throw std::runtime_error("GDI+");
        set_scale(1);
        auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(102), RT_RCDATA);
        auto data = LockResource(LoadResource(nullptr, resource));
        if (data) scene_stream = SHCreateMemStream(static_cast<const BYTE*>(data), SizeofResource(nullptr, resource));
        if (scene_stream) scene.reset(Gdiplus::Image::FromStream(scene_stream));
    }

    std::array<HFONT, 7> set_scale(double ratio) {
        if (ratio == scale) return {};
        const auto previous = fonts;
        scale = ratio;
        const int px[] = {13, 16, 16, 25, 45, 11, 10};
        const int weight[] = {FW_NORMAL, FW_NORMAL, FW_SEMIBOLD, FW_BOLD, FW_BOLD, FW_NORMAL, FW_NORMAL};
        for (size_t n = 0; n < fonts.size(); ++n) {
            fonts[n] = CreateFontW(-pixels(px[n]), 0, 0, 0, weight[n], FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        }
        return previous;
    }

    int pixels(int logical) const { return static_cast<int>(std::lround(scale * logical)); }

    ~Assets() {
        for (auto font : fonts) DeleteObject(font);
        DeleteObject(field);
        scene.reset();
        if (scene_stream) scene_stream->Release();
        if (token) Gdiplus::GdiplusShutdown(token);
    }

    HFONT font(Text size) const { return fonts[static_cast<size_t>(size)]; }
};

inline Gdiplus::Color color(COLORREF value) {
    return {255, GetRValue(value), GetGValue(value), GetBValue(value)};
}

inline void rounded(Gdiplus::Graphics& graphics, const RECT& rect, int radius, COLORREF fill,
                    COLORREF stroke = CLR_INVALID, Gdiplus::Image* scene = nullptr) {
    const auto x = static_cast<INT>(rect.left);
    const auto y = static_cast<INT>(rect.top);
    const auto w = static_cast<INT>(rect.right - rect.left);
    const auto h = static_cast<INT>(rect.bottom - rect.top);
    if (w <= 0 || h <= 0) return;
    auto d = std::min({radius * 2, w, h});
    Gdiplus::GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(color(fill));
    graphics.FillPath(&brush, &path);
    if (scene) {
        auto state = graphics.Save();
        graphics.SetClip(&path);
        const int width = h * 480 / 220;
        graphics.DrawImage(scene, x + w - width, y, width, h);
        graphics.Restore(state);
    }
    if (stroke != CLR_INVALID) {
        Gdiplus::Pen outline(color(stroke), 1.0f);
        graphics.DrawPath(&outline, &path);
    }
}

inline void snowfall(Gdiplus::Graphics& graphics, const RECT& client, const Assets& assets) {
    Gdiplus::LinearGradientBrush sky(Gdiplus::Point(0, 0), Gdiplus::Point(0, client.bottom),
                                     color(RGB(16, 55, 72)), color(RGB(17, 83, 97)));
    graphics.FillRectangle(&sky, 0, 0, static_cast<int>(client.right), static_cast<int>(client.bottom));
    Gdiplus::SolidBrush snow(Gdiplus::Color(120, 216, 246, 255));
    for (int y = 0; y < client.bottom; y += std::max(1, assets.pixels(65)))
        for (int x = 0; x < client.right; x += std::max(1, assets.pixels(93))) {
            int d = std::max(1, assets.pixels(3));
            graphics.FillEllipse(&snow, x + assets.pixels(11), y + assets.pixels(12), d, d);
            graphics.FillEllipse(&snow, x + assets.pixels(56), y + assets.pixels(39), d, d);
        }
}

inline int draw_text(HDC dc, const Assets& assets, const std::wstring& text, RECT rect,
                      Text style, COLORREF ink, UINT flags) {
    auto previous = SelectObject(dc, assets.font(style));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ink);
    auto height = DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags | DT_NOPREFIX);
    SelectObject(dc, previous);
    return height;
}
} // namespace theme
