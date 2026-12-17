#pragma once

#include "../bot.hpp"

namespace zcy {

// A phase route ends at an observed launch rather than an arbitrary frame.
// Do not chase a lost trace or leave a functioning lane to recover one.
inline bool Bot::recover_volley(const Tank& tank, Vec& waypoint) const {
    const bool heavy = tank.role == "heavy";
    const int role = heavy ? 2 : tank.role == "assault" ? 1 : 0;
    const Tower& tower = towers[1-side];
    if (tick < 32 || tank.hp <= 16 || (role == 0 && !counterattack)) return false;
    for (const auto& plan : phase_routes) {
        if (role != plan.role || side != plan.side || tower.locks != plan.locks ||
            field_name != plan.field) continue;
        if (plan_tower_shot(tank.pos, heavy, true).impact) return false;
        Vec launch = plan.path[plan.count-1];
        if (!free_point(launch) || !plan_tower_shot(launch, heavy, false).impact) continue;
        if (distance(tank.pos, launch) > 14) continue;
        double remaining = 0, best = INF;
        for (int i = plan.count-1; i >= 0; --i) {
            const Vec turn = plan.path[i];
            if (i < plan.count-1) {
                if (!clear_path(turn, plan.path[i+1])) break;
                remaining += distance(turn, plan.path[i+1]);
            }
            const double gap = distance(tank.pos, turn);
            if (gap < .35 || gap > 4.0 || !clear_path(tank.pos, turn) ||
                enemy_blocks_path(tank, turn)) continue;
            if (distance(turn, tower.pos) > distance(tank.pos, tower.pos) + .5) continue;
            // Avoid a long retreat to the beginning of a historical lane.
            if (gap + remaining > distance(tank.pos, launch)*1.5 + 1.5) continue;
            double value = gap + remaining - .1*gap;
            for (const Tank& ally : allies) {
                if (ally.id != tank.id && segment_distance(tank.pos-ally.pos,
                    turn-ally.pos-ally.velocity*std::min(5., 4*gap)) < .79) value += 4;
            }
            if (value < best) { best = value; waypoint = turn; }
        }
        if (best < INF) return true;
    }
    return false;
}

}  // namespace zcy
