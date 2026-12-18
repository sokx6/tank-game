#pragma once

#include "../bot.hpp"

namespace zcy {

// A panel can still be on a teammate's route after our runner has
// reached a different corridor. Check the time to an actual shot
// before spending an entire reload opening that panel.
inline bool Bot::bypass_side_cover(const Tank& tank, Vec origin, Vec opening,
                                   Vec direction, bool boost) const {
    const Tower& tower=towers[1-side];
    const Vec axis=(tower.pos-tank.pos).unit();
    if (!tank.skill_ready || tower.locks>1 || tower.shield>=15 || distance(origin,tower.pos)>16.5 ||
        direction.length()<.45 || dot((opening-origin).unit(),axis)>.5 ||
        dot(axis,direction.unit())<.45) return false;
    for (const Tank& ally : allies)
        if (ally.id!=tank.id && distance(ally.pos,opening)<2.6) return false;
    const double speed=next_move_speed(tank,boost);
    for (double turn : {0.,-.35,.35,-.65,.65}) {
        Vec p=tank.pos;
        double h=tank.heading;
        const Vec run=axis*std::cos(turn)+Vec{-axis.y,axis.x}*std::sin(turn);
        for (int i=0; i<14; ++i) {
            const Vec q=drive_position(p,drive_step(i ? run : direction,h,
                std::max(2.5,speed-.05625*i)));
            if (distance(p,q)<.06 || enemy_blocks_path(tank,q)) break;
            p=q;
            if (plan_tower_shot(p,false,true,i+1).impact) return true;
        }
    }
    return false;
}

}  // namespace zcy
