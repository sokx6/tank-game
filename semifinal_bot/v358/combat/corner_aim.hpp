#pragma once

#include "../bot.hpp"

namespace zcy {

// A sidestep can briefly put the launch point behind a corner. Keep the
// bearing from the last clear position during the return step. This only
// rotates the turret. The normal firing checks have to pass again.
inline void Bot::keep_corner_aim(Vec origin, const DuelShot& duel,
                                 bool engage, Vec& target) {
    if (engage) {
        if (duel.target_id >= 0 && distance(origin,duel.aim) <= 4.2)
            corner_aim = {tick,duel.target_id,origin};
        return;
    }
    if (plan_tower_shot(origin,false,false).impact) return;
    // A shield can expire on the next observation. Face the scout during
    // a sustained block so the first vulnerable frame can be used.
    for (const Tank& other : enemies) {
        if (other.role == "scout" && other.shielded &&
            distance(origin,other.pos) < 1.35 && clear_shot(origin,other.pos) &&
            !resource_blocks(origin,other.pos)) {
            target = other.pos;
            return;
        }
    }
    if (tick-corner_aim.tick > 2 || distance(origin,corner_aim.origin) > .55) return;
    for (const Tank& other : enemies) {
        if (other.id != corner_aim.id || other.shielded || distance(origin,other.pos) > 4.2)
            continue;
        if (clear_shot(origin,other.pos) || !clear_shot(corner_aim.origin,other.pos) ||
            resource_blocks(corner_aim.origin,other.pos)) return;
        target = origin + (other.pos-corner_aim.origin);
        return;
    }
}

}  // namespace zcy
