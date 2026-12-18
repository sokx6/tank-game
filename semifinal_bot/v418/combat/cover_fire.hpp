#pragma once

#include "../bot.hpp"

namespace zcy {

inline bool Bot::cover_aim(Vec origin, const Rect& rect, bool heavy, Vec& aim) const {
    aim = {clamp(origin.x, rect.x + 0.24, rect.x + rect.w - 0.24),
           clamp(origin.y, rect.y + 0.24, rect.y + rect.h - 0.24)};
    double gap = distance(origin, aim);
    if (heavy) return gap >= 1 && gap <= 9;
    if (gap > 12.5) return false;
    for (const Rect& wall : walls) {
        if (wall.x == rect.x && wall.y == rect.y && wall.w == rect.w && wall.h == rect.h) continue;
        if (segment_intersects(origin, aim, wall)) return false;
    }
    return true;
}

inline const Cover* Bot::opening_shot(const Tank& tank, Vec origin, Vec& target) const {
    if (covers.empty() || tank.role == "scout") return nullptr;
    bool heavy = tank.role == "heavy";
    const Cover* result = nullptr;
    double maximum = -INF;
    for (size_t i = 0; i < covers.size(); ++i) {
        const Cover& cover = covers[i];
        double demand = 0;
        for (const Tank& ally : allies) {
            auto plan = route_covers.find(ally.id);
            if (plan == route_covers.end()) continue;
            auto found = std::find(plan->second.begin(), plan->second.end(), int(i));
            if (found != plan->second.end()) demand += found == plan->second.begin() ? 2.0 : 1.0;
        }
        Vec aim;
        if (demand == 0 || !cover_aim(origin, cover.rect, heavy, aim)) continue;
        double score = 2.0 * demand - distance(origin, aim) * 0.1;
        // The assault can take the near panel while the heavy shoots over it at the far panel.
        if (heavy) {
            for (const Tank& ally : allies) {
                Vec direct;
                if (ally.role == "assault" && ally.reload <= 8 &&
                    (ally.skill_ready || cover.hp <= 24) && cover_aim(ally.pos, cover.rect, false, direct))
                    score -= 12;
            }
        }
        if (score > maximum) { maximum = score; result = &cover; target = aim; }
    }
    return result;
}

}  // namespace zcy
