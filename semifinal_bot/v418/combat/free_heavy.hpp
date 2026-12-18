#pragma once

#include "../bot.hpp"

namespace zcy {

// A repeated head-on collision lets an enemy scout park a heavy outside
// tower range. Use an ordinary assault shot while passing the blocked
// crossing. Never spend an active burst or displace an available tower hit.
inline DuelShot Bot::free_heavy(const Tank& assault, Vec origin) const {
    const Tower& tower = towers[1-side];
    if (tick < 55 || tick > 160 || tower.locks < 2 || assault.burst ||
        assault.reload > 3 || assault.hp <= 24) return {};
    const Tank *heavy = nullptr, *scout = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "heavy") heavy = &ally;
    for (const Tank& other : enemies)
        if (other.role == "scout") scout = &other;
    if (!heavy || !scout || scout->shielded || scout->hp > 104 ||
        distance(scout->pos,heavy->pos) > 1.55 || distance(origin,scout->pos) > 5.5 ||
        distance(heavy->pos,tower.pos) <= 11.5 || heavy->velocity.length() > .09 ||
        scout->velocity.length() > .14 || !clear_shot(origin,scout->pos) ||
        resource_blocks(origin,scout->pos,.04)) return {};
    // The runner must be able to reload in time for its own entry. A
    // close finish can instead release the heavy for the next tower phase.
    if (scout->hp > 24 && distance(origin,tower.pos) < 16.9) {
        Vec lane;
        double due = INF;
        if (nearby_firing_lane(assault,lane,&due) && due < 20) return {};
    }
    return duel_shot(assault,origin,*scout);
}

}  // namespace zcy
