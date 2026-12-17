#pragma once

#include "../bot.hpp"

namespace zcy {

inline bool Bot::free_point(Vec point, double radius) const {
    if (point.x < radius || point.y < radius || point.x > width - radius || point.y > height - radius)
        return false;
    for (const Rect& r : obstacles) {
        Vec nearest{clamp(point.x, r.x, r.x + r.w), clamp(point.y, r.y, r.y + r.h)};
        if (distance(point, nearest) < radius - 1e-6) return false;
    }
    for (const Tower& tower : towers)
        if (distance(point, tower.pos) < 1.35 + radius - 1e-6) return false;
    return true;
}

inline bool Bot::clear_path(Vec a, Vec b) const {
    int steps = std::max(1, int(std::ceil(distance(a, b) / 0.2)));
    for (int i = 1; i <= steps; ++i)
        if (!free_point(a + (b - a) * (double(i) / steps))) return false;
    return true;
}

inline Vec Bot::drive_position(Vec start, Vec delta) const {
    Vec end = start + delta;
    if (clear_path(start, end)) return end;
    Vec slide{end.x, start.y};
    if (clear_path(start, slide)) return slide;
    slide = {start.x, end.y};
    return clear_path(start, slide) ? slide : start;
}

inline double Bot::next_move_speed(const Tank& tank, bool boost) const {
    if (boost && tank.boost_cooldown <= 1) return 3.625;
    return std::max(2.5, tank.speed - 0.05625);
}

inline bool Bot::clear_shot(Vec a, Vec b, double margin) const {
    for (const Rect& wall : walls) {
        Rect bounds{wall.x - margin, wall.y - margin,
                    wall.w + 2 * margin, wall.h + 2 * margin};
        if (segment_intersects(a, b, bounds)) return false;
    }
    return true;
}

inline bool Bot::resource_blocks(Vec origin, Vec contact, double margin) const {
    // The engine tests the segment inside the muzzle offset before spawning a shot.
    for (Vec station : active_resources)
        if (segment_distance(origin - station, contact - station) <= 0.72 + margin) return true;
    return false;
}

inline bool Bot::lane_intercepted(Vec start, Vec ray, double length, int release) const {
    for (const Tank& enemy : enemies) {
        const Vec offset = enemy.pos - start;
        const double along = dot(offset, ray);
        const double drift = enemy.velocity.length() * 7.0 + 0.46;
        if (along < -drift || along > length + drift ||
            std::abs(offset.x * ray.y - offset.y * ray.x) > drift) continue;
        for (int step = 0; step * 1.2 < length; ++step) {
            const double begin = step * 1.2;
            const double end = std::min(length, begin + 1.2);
            if (along - drift > end || along + drift < begin) continue;
            const Vec predicted = offset + enemy.velocity * std::min(release + step, 7);
            const double closest = clamp(dot(predicted, ray), begin, end);
            const Vec miss = predicted - ray * closest;
            if (dot(miss, miss) < 0.45 * 0.45) return true;
        }
    }
    return false;
}

}  // namespace zcy
