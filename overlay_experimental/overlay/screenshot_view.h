#pragma once

#include <algorithm>
#include <cmath>

namespace screenshots {

struct PreviewRect {
    float x, y, w, h;

    static PreviewRect fit(float width, float height, float image_w, float image_h)
    {
        if (width <= 0 || height <= 0 || image_w <= 0 || image_h <= 0) return {};
        const float scale = (std::min)(width / image_w, height / image_h);
        const float w = image_w * scale, h = image_h * scale;
        return {(width - w) * .5f, (height - h) * .5f, w, h};
    }

    bool contains(float px, float py) const
    {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};

// Offsets are measured in fitted image widths/heights. Resizing the viewer
// preserves the source point in the middle, including on letterboxed images.
class PreviewView {
    float scale = 1.f;
    float offset_x = 0.f, offset_y = 0.f;

public:
    static constexpr float max_zoom = 5.f;
    float zoom() const { return scale; }

    PreviewRect bounds(const PreviewRect &fit) const
    {
        return {fit.x - offset_x * fit.w, fit.y - offset_y * fit.h, fit.w * scale, fit.h * scale};
    }

    void zoom_at(const PreviewRect &fit, float value, float x, float y)
    {
        const auto old = bounds(fit);
        if (old.w <= 0 || old.h <= 0) return;
        const float next = std::clamp(value, 1.f, max_zoom);
        // Keep the source pixel under the pointer stationary. When zooming
        // out, stop at the fitted edges instead of exposing empty space.
        offset_x = std::clamp(offset_x + (next - scale) * (x - old.x) / old.w, 0.f, next - 1.f);
        offset_y = std::clamp(offset_y + (next - scale) * (y - old.y) / old.h, 0.f, next - 1.f);
        scale = next;
    }

    void wheel(const PreviewRect &fit, float steps, float x, float y)
    {
        if (steps && bounds(fit).contains(x, y))
            zoom_at(fit, scale * std::pow(1.2f, steps), x, y);
    }

    void pan(const PreviewRect &fit, float dx, float dy)
    {
        if (fit.w <= 0 || fit.h <= 0) return;
        offset_x = std::clamp(offset_x - dx / fit.w, 0.f, scale - 1.f);
        offset_y = std::clamp(offset_y - dy / fit.h, 0.f, scale - 1.f);
    }
};

} // namespace screenshots
