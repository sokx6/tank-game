#pragma once

#include "../bot.hpp"

namespace zcy {

// A stationary scout with no firing lane can keep looking through a wall
// after the runner disappears. Spend one reload moving to an actual bend.
inline bool Bot::release_idle_scout(const Tank& scout, Vec& waypoint) {
    const bool continuing = tick < idle_scout_until;
    if (!continuing && (tick < 110 || stalled_ticks[scout.id] < 10)) return false;
    const auto cancel = [&]() { idle_scout_until = -1; return false; };
    if (scout.hp <= 32 || tick-last_contact < 8 || distance(scout.pos,towers[1-side].pos) > 24 ||
        plan_tower_shot(scout.pos,false,true).impact || incoming_mortar_targets(scout,6))
        return cancel();
    for (const Tank& foe : enemies) {
        const double gap = distance(scout.pos,foe.pos);
        if (gap < 4.5 || (foe.role == "assault" && gap < 10) ||
            (gap < 10 && clear_shot(scout.pos,foe.pos) && !resource_blocks(scout.pos,foe.pos)))
            return cancel();
    }
    if (!continuing || distance(scout.pos,idle_scout_bend) < .25 ||
        !clear_path(scout.pos,idle_scout_bend)) {
        if (!first_firing_bend(scout,idle_scout_bend,true,true)) return cancel();
        if (!continuing) idle_scout_until = tick + 15;
    }
    if (enemy_blocks_path(scout,idle_scout_bend)) return cancel();
    waypoint = idle_scout_bend;
    return true;
}

}  // namespace zcy
