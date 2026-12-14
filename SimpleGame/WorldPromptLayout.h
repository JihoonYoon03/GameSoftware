#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace tutorial::worldprompt
{
struct Rect
{
    float x, y, w, h;
};

// All rectangles are in logical viewport coordinates (after world zoom).
class Layout
{
  public:
    static constexpr float Gap = 4.f;

    void Reset(float width, float height, bool exteriorHud)
    {
        width_ = width;
        height_ = height;
        occupied_.clear();
        if (exteriorHud)
        {
            // Top-left objective and location/progress strip, top-right minimap (including legend
            // and destination distance), then the three bottom HUD panels. These match the logical
            // viewport bounds in Hud.cpp; the minimap and right panel follow the right edge.
            occupied_.push_back({20.f, 20.f, 472.f, 140.f});
            occupied_.push_back({width - 238.f, 48.f, 218.f, 226.f});
            occupied_.push_back({20.f, 642.f, 288.f, 144.f});
            occupied_.push_back({width - 292.f, 642.f, 272.f, 148.f});
            occupied_.push_back({(width - 1280.f) * .5f + 328.f, 758.f, 624.f, 28.f});
        }
    }

    static bool Overlaps(Rect a, Rect b)
    {
        return a.x < b.x + b.w + Gap && a.x + a.w + Gap > b.x &&
               a.y < b.y + b.h + Gap && a.y + a.h + Gap > b.y;
    }

    // Prefer the unchanged anchor-centered position, then the shortest clear displacement
    // in any direction (with vertical movement winning ties).
    std::optional<Rect> Place(Rect preferred)
    {
        if (preferred.w <= 0.f || preferred.h <= 0.f || preferred.w > width_ - 2 * Gap ||
            preferred.h > height_ - 2 * Gap)
        {
            return std::nullopt;
        }
        const float maxX = width_ - Gap - preferred.w;
        const float maxY = height_ - Gap - preferred.h;
        preferred.x = std::clamp(preferred.x, Gap, maxX);
        preferred.y = std::clamp(preferred.y, Gap, maxY);
        const auto clear = [&](Rect r) {
            return std::none_of(occupied_.begin(), occupied_.end(), [&](Rect b) { return Overlaps(r, b); });
        };
        if (clear(preferred))
        {
            occupied_.push_back(preferred);
            return preferred;
        }
        auto inColumn = [&](float x) -> std::optional<Rect> {
            Rect trial{x, preferred.y, preferred.w, preferred.h};
            if (clear(trial))
                return trial;
            std::optional<Rect> best;
            auto tryY = [&](float y) {
                if (y < Gap || y > maxY)
                    return;
                trial.y = y;
                if (clear(trial) && (!best || std::abs(y - preferred.y) < std::abs(best->y - preferred.y)))
                    best = trial;
            };
            for (const auto &other : occupied_)
            {
                if (x < other.x + other.w + Gap && x + preferred.w + Gap > other.x)
                {
                    tryY(other.y - preferred.h - Gap);
                    tryY(other.y + other.h + Gap);
                }
            }
            return best;
        };
        auto best = inColumn(preferred.x);
        const auto distanceSquared = [&](Rect r) {
            const float dx = r.x - preferred.x, dy = r.y - preferred.y;
            return dx * dx + dy * dy;
        };
        auto tryX = [&](float x) {
            if (x < Gap || x > maxX)
                return;
            const float dx = x - preferred.x;
            // No point in this column can beat the current best if the horizontal
            // displacement alone is already too large.
            if (best && dx * dx >= distanceSquared(*best))
                return;
            if (auto trial = inColumn(x))
            {
                if (!best || distanceSquared(*trial) < distanceSquared(*best))
                    best = trial;
            }
        };
        for (const auto &other : occupied_)
        {
            tryX(other.x - preferred.w - Gap);
            tryX(other.x + other.w + Gap);
        }
        if (best)
            occupied_.push_back(*best);
        // Do not draw another overlapping prompt when an extremely dense view has no room.
        return best;
    }

  private:
    float width_ = 1280.f, height_ = 800.f;
    std::vector<Rect> occupied_;
};
} // namespace tutorial::worldprompt
