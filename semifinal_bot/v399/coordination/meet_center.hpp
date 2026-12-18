#pragma once

#include "../bot.hpp"

namespace zcy {

// Cut across a central approach before the scout commits to an empty flank.
// Use only the observed runner. Let the usual contact and siege logic take
// over as soon as a direct intercept or a timely tower shot becomes possible.
inline ScoutCover Bot::meet_center(const Tank& scout) {
    if (tick < 28 || tick > 95 || scout.hp <= 48 || towers[1-side].locks != 3 ||
        plan_tower_shot(scout.pos, false, true).impact) return {};
    for (const auto& runner : enemies) {
        if (runner.role != "assault" || runner.shielded) continue;
        const Vec home = towers[side].pos - runner.pos;
        const Vec offset = scout.pos - runner.pos;
        const double gap = offset.length();
        const bool following = tick - middle_seen <= 6;
        if (gap < 3.2 || gap > 12.1 || home.length() < 12.5 ||
            home.length() > 19.5 || dot(home.unit(), offset) < 1.0) continue;
        if (!following) {
            // A paused runner can be waiting behind a corner. Do not wait
            // for forward velocity if it is already in the central passage.
            if (middle_start >= 0 || std::abs(home.y) > 1.4 ||
                std::abs(offset.y) < 3.0 || gap < 7 ||
                dot(runner.velocity, home.unit()) < -.04) continue;
            double due = INF;
            Vec lane;
            if (nearby_firing_lane(scout, lane, &due) && due <= 15) continue;
        } else if (tick - middle_start >= 36) continue;
        if (!following || tick - middle_turn >= 4 || distance(scout.pos, middle_goal) < .4 ||
            !clear_path(scout.pos, middle_goal)) {
            Vec meet = runner.pos;
            for (int dt : {16, 12, 8, 4, 0}) {
                const Vec projected = runner.pos + runner.velocity * dt;
                if (!clear_path(runner.pos, projected)) continue;
                meet = projected;
                for (double lead : {2.25, 1.1}) {
                    const Vec inside = projected + home.unit() * lead;
                    if (clear_path(projected, inside)) { meet = inside; break; }
                }
                break;
            }
            std::vector<int> gates;
            middle_goal = clear_path(scout.pos, meet) ? meet :
                route(scout, &runner, {}, gates, &meet);
            middle_turn = tick;
        }
        if (distance(scout.pos, middle_goal) < .1) continue;
        if (!following) middle_start = tick;
        middle_seen = tick;
        return {&runner, middle_goal};
    }
    return {};
}

}  // namespace zcy
