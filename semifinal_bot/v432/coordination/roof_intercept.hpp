#pragma once

#include "../bot.hpp"

namespace zcy {

// The blue scout starts below the central void. If the other runner
// commits to the upper pass, cross *before* the mortar gets to the choke.
// A few ticks of lost sight are normal in the grass above that pass.
inline bool Bot::roof_intercept(const Tank& scout, Vec& point, ScoutCover& chase) {
    if (side!=1 || field_name!=u8"光谷·屋顶花园" || tick<38 || tick>120 ||
        scout.hp<=48 || scout.pos.x<18.5 || scout.pos.x>25.8 ||
        scout.pos.y<8.65 || towers[side].locks<2) return false;
    const Tank* runner=nullptr;
    for (const Tank& e:enemies) {
        if (e.role!="assault") continue;
        if (e.pos.y>8.4 || e.pos.x<15. || e.pos.x>27. ||
            distance(e.pos,scout.pos)<2.3 || e.shielded) {
            roof_seen=-100;
            return false;
        }
        runner=&e;
        roof_seen=tick;
    }
    if (tick-roof_seen>12 || incoming_mortar_targets(scout,6)) return false;
    // Accept the furthest clear bend, without reversing into the void.
    constexpr Vec bends[]={{24.0,7.65},{23.65,10.85},{23.35,11.6},
                           {21.55,12.55},{21.5,15.2},{21.55,17.5}};
    for (const Vec p:bends) {
        if (p.y>scout.pos.y+.1 || distance(p,scout.pos)<.15 ||
            !clear_path(scout.pos,p) || enemy_blocks_path(scout,p)) continue;
        roof_bend=point=p;
        roof_tick=tick;
        if (runner) chase={runner,p};
        return true;
    }
    return false;
}

}  // namespace zcy
