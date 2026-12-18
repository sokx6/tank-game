#pragma once

#include "../bot.hpp"

namespace zcy {

// If our scout has crossed the first junction on an empty wing, reveal
// the middle from our side of the next fork. Only an observed assault
// can become a target. Never leave a firing station to search for one.
inline bool Bot::sweep_fork(const Tank& scout, Vec& waypoint, ScoutCover& chase) {
    const Vec home = towers[side].pos;
    // On uninterrupted ground the original attack can cross the middle later.
    if (obstacles.size() == walls.size()) return false;
    if (tick < 47 || tick > 112 || runner_close >= 0 || scout.hp < 80 ||
        towers[1-side].locks < 3 || plan_tower_shot(scout.pos,false,true).impact) return false;
    const Tank* runner = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role == "assault") runner = &foe;
    if (sweep_start < 0) {
        if (runner || tick > 58 || runner_seen >= 0 || std::abs(scout.pos.y-home.y) < 3. ||
            distance(home,scout.pos)<6.) return false;
        for (const Tank& foe : enemies)
            if (distance(foe.pos,scout.pos)<3.) return false;
        sweep_start=tick;
        sweep_point = home + Vec{side ? -6.5 : 6.5, scout.pos.y < home.y ? 4.5 : -4.5};
    }
    if (tick - sweep_start > 57) return false;
    if (runner) {
        const Vec inward = home - runner->pos;
        if (distance(scout.pos,runner->pos)<4. || inward.length()<6. || runner->shielded) return false;
        const Vec future = runner->pos + runner->velocity*16.;
        Vec p = clear_path(runner->pos,future) ? future : runner->pos;
        sweep_point = p + inward.unit()*std::min(4.,distance(p,scout.pos)*.4);
        if (!clear_path(p,sweep_point)) sweep_point=p;
        sweep_found=tick;
    } else if (tick - sweep_start > 26 && tick - sweep_found > 6) return false;
    if (distance(scout.pos,sweep_point)<.6) return false;
    if (clear_path(scout.pos,sweep_point)) {
        sweep_leg=sweep_point;
        sweep_update=-100;
    } else if (tick - sweep_update >= 4 || distance(scout.pos,sweep_leg)<.35 ||
               !clear_path(scout.pos,sweep_leg)) {
        std::vector<int> panels;
        sweep_leg=route(scout,runner,{},panels,&sweep_point);
        sweep_update=tick;
        if (!panels.empty()) return false;
    }
    if (distance(scout.pos,sweep_leg)<.1) return false;
    if (runner) chase={runner,sweep_leg};
    else waypoint=sweep_leg;
    return true;
}

}  // namespace zcy
