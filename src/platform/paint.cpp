#include "paint.h"
#include "graphics.h"
#include "dwrite_measurer.h"
#include <dwrite.h>
#include <algorithm>
#include <cmath>

namespace px {
namespace {
D2D1_ROUNDED_RECT box(float x, float y, float w, float h, float r) {
    return {{x, y, x + w, y + h}, r, r};
}
constexpr float dipPerMm = 96.f / 25.4f;
} // namespace
struct Painter::Resources {
    DirectWriteMeasurer& fonts;
    Text error;
    ID2D1RenderTarget* target = nullptr;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> solid, dashed;
    float dashWidth = 0;
    uint32_t last = 0;
    ID2D1SolidColorBrush* ink(uint32_t color) {
        if (last != color) {
            const uint32_t alpha = color >> 24;
            brush->SetColor(D2D1::ColorF(color & 0xFFFFFF, alpha ? float(alpha) / 255 : 1));
            last = color;
        }
        return brush.Get();
    }
    ID2D1StrokeStyle* pen(bool dash, float width) {
        auto& stroke = dash ? dashed : solid;
        if (!stroke || (dash && dashWidth != width)) {
            const float lengths[]{1.1f * dipPerMm / width, .75f * dipPerMm / width};
            auto props = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                     D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, 10,
                                                     dash ? D2D1_DASH_STYLE_CUSTOM : D2D1_DASH_STYLE_SOLID);
            if (!checkGraphics(factory->CreateStrokeStyle(props, dash ? lengths : nullptr, dash ? 2 : 0,
                                                          stroke.ReleaseAndGetAddressOf()),
                               "Create stroke", error))
                return nullptr;
            if (dash) dashWidth = width;
        }
        return stroke.Get();
    }
};
Painter::Painter(DirectWriteMeasurer& fonts) : data(std::make_unique<Resources>(fonts)) {}
Painter::~Painter() = default;
const Text& Painter::error() const {
    return data->error.empty() ? data->fonts.error : data->error;
}
HRESULT Painter::attach(ID2D1RenderTarget* target) {
    data->error.clear();
    data->brush.Reset();
    data->solid.Reset();
    data->dashed.Reset();
    data->factory.Reset();
    data->target = target;
    data->last = 0;
    if (target) {
        if (!data->fonts.error.empty()) data->fonts.reset();
        target->GetFactory(&data->factory);
        auto hr = target->CreateSolidColorBrush(D2D1::ColorF(0u), &data->brush);
        if (FAILED(hr)) return hr;
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    return S_OK;
}
void Painter::fill(float x, float y, float w, float h, uint32_t c, float r) {
    data->target->FillRoundedRectangle(box(x, y, w, h, r), data->ink(c));
}
void Painter::stroke(float x, float y, float w, float h, uint32_t c, float thickness, float r, bool dashed) {
    data->target->DrawRoundedRectangle(box(x, y, w, h, r), data->ink(c), thickness, dashed ? data->pen(true,thickness) : nullptr);
}
void Painter::line(float x1, float y1, float x2, float y2, uint32_t c, float thickness) {
    data->target->DrawLine({x1, y1}, {x2, y2}, data->ink(c), thickness);
}
void Painter::path(std::span<const Point> points, uint32_t color, float width, bool dashed) {
    if (points.size() < 2 || width <= 0) return;
    auto convert = [](Point p) { return D2D1_POINT_2F{float(p.x), float(p.y)}; };
    auto finite = [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    auto* target = data->target;
    auto* brush = data->ink(color);
    auto* pen = data->pen(dashed, width);
    if (!pen) return;
    if (points.size() == 2) {
        if (finite(points[0]) && finite(points[1]))
            target->DrawLine(convert(points[0]), convert(points[1]), brush, width, pen);
        return;
    }
    ComPtr<ID2D1PathGeometry> geometry;
    ComPtr<ID2D1GeometrySink> sink;
    if (!checkGraphics(data->factory->CreatePathGeometry(&geometry), "Create path", data->error) ||
        !checkGraphics(geometry->Open(&sink), "Open path", data->error)) return;
    constexpr auto end = D2D1_FIGURE_END_OPEN;
    bool open = false;
    for (auto p : points) {
        if (!finite(p)) {
            if (open) sink->EndFigure(end);
            open = false;
        } else if (open) {
            sink->AddLine(convert(p));
        } else {
            sink->BeginFigure(convert(p), D2D1_FIGURE_BEGIN_HOLLOW);
            open = true;
        }
    }
    if (open) sink->EndFigure(end);
    if (!checkGraphics(sink->Close(), "Close path", data->error)) return;
    target->DrawGeometry(geometry.Get(), brush, width, pen);
}
void Painter::glyphs(float x, float y, float scale, uint32_t color, std::span<const uint8_t> paths,
                     std::span<const uint16_t> offsets, std::span<const GlyphPlacement> placements) {
    ComPtr<ID2D1PathGeometry> geometry;
    ComPtr<ID2D1GeometrySink> sink;
    if (!checkGraphics(data->factory->CreatePathGeometry(&geometry), "Create glyphs", data->error) ||
        !checkGraphics(geometry->Open(&sink), "Open glyphs", data->error)) return;
    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    for (auto placement : placements) {
        const auto* cursor = paths.data() + offsets[placement.glyph];
        const auto* end = paths.data() + offsets[placement.glyph + 1];
        int u = placement.x, v = placement.y;
        auto delta = [&]() -> int {
            const uint8_t byte = *cursor++;
            if (byte != 128) return static_cast<int8_t>(byte);
            const int value = cursor[0] | (cursor[1] << 8);
            cursor += 2;
            return static_cast<int16_t>(value);
        };
        auto point = [&] {
            u += delta();
            v += delta();
            return D2D1::Point2F(x + scale * u, y + scale * v);
        };
        bool open = false;
        while (cursor < end) {
            const auto header = *cursor++;
            for (int i = 0; i < (header & 63); ++i) {
                switch (header >> 6) {
                case 0:
                    if (open) sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->BeginFigure(point(), D2D1_FIGURE_BEGIN_FILLED);
                    open = true;
                    break;
                case 1: sink->AddLine(point()); break;
                case 2: sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{point(), point()}); break;
                case 3: sink->AddBezier(D2D1_BEZIER_SEGMENT{point(), point(), point()}); break;
                }
            }
        }
        if (open) sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    if (checkGraphics(sink->Close(), "Close glyphs", data->error))
        data->target->FillGeometry(geometry.Get(), data->ink(color));
}
void Painter::dot(float x, float y, float r, uint32_t c) {
    data->target->FillEllipse(D2D1::Ellipse({x, y}, r, r), data->ink(c));
}
void Painter::tftMark(float x, float y, float size) {
    const float scale = size / 100, width = 7 * scale;
    auto pt = [&](float u, float v) { return D2D1::Point2F(x + u * scale, y + v * scale); };
    auto* pen = data->pen(false, width);
    if (!pen) return;
    for (bool active : {false, true}) {
        ComPtr<ID2D1PathGeometry> rail;
        ComPtr<ID2D1GeometrySink> sink;
        if (!checkGraphics(data->factory->CreatePathGeometry(&rail), "Create TFT rail", data->error) ||
            !checkGraphics(rail->Open(&sink), "Open TFT rail", data->error)) return;
        sink->BeginFigure(pt(active ? 59.f : 78.f, 76), D2D1_FIGURE_BEGIN_HOLLOW);
        if (!active) sink->AddLine(pt(59, 76));
        auto arc = [&](float u, float v) {
            sink->AddArc(D2D1::ArcSegment(pt(u, v), {10 * scale, 10 * scale}, 0,
                                          D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        };
        arc(49, 66);
        sink->AddLine(pt(49, 34));
        arc(59, 24);
        sink->AddLine(pt(active ? 70.f : 78.f, 24));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (!checkGraphics(sink->Close(), "Close TFT rail", data->error)) return;
        data->target->DrawGeometry(rail.Get(), data->ink(active ? 0x38bdf8 : 0x38ffffff), width, pen);
    }
    auto* gate = data->ink(0xffffffff);
    data->target->DrawLine(pt(33, 28), pt(33, 72), gate, width, pen);
    data->target->DrawLine(pt(19, 50), pt(33, 50), gate, width, pen);
}
void Painter::clip(float x, float y, float w, float h) {
    data->target->PushAxisAlignedClip({x, y, x + w, y + h}, D2D1_ANTIALIAS_MODE_ALIASED);
}
void Painter::unclip() {
    data->target->PopAxisAlignedClip();
}
void Painter::text(float x, float y, float w, float h, std::string_view value, float size, uint32_t c, bool bold,
                   int align) {
    if (value.empty() || w <= 0 || h <= 0) return;
    clip(x, y, w, h);
    while (!value.empty()) {
        const auto end = value.find('\n');
        const auto line = value.substr(0, end);
        float pen = x;
        if (align) pen += (w - data->fonts.advance(line, size, bold)) * (align == 1 ? .5f : 1.f);
        textRuns(line, [&](std::string_view part, char script) {
            const float baseline = script ? data->fonts.layout("M", size, bold).baseline : 0;
            auto measured = data->fonts.layout(part, script ? size * .75f : size, bold);
            if (!measured.layout) return;
            float top = y;
            if (script) top += baseline - measured.baseline + size * (script == '_' ? .19f : -.36f);
            data->target->DrawTextLayout({pen, top}, measured.layout, data->ink(c), D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
            pen += measured.advance;
        });
        if (end == value.npos) break;
        value.remove_prefix(end + 1);
        y += size * 1.3f;
    }
    unclip();
}
} // namespace px
