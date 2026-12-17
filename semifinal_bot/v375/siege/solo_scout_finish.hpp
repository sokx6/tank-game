#pragma once

#include "../bot.hpp"

namespace zcy {

// When the attacking pair has lost its firing lanes, the scout must
// replace that pressure during any remaining phase, including 150/225 HP.
// The normal combat planner still takes immediately useful eliminations.
inline bool Bot::restore_scout_pressure(const Tank& scout, Vec& lane) {
    const Tower& tower = towers[1-side];
    const auto cancel = [&]() { scout_finish_until = -1; return false; };
    const bool final_finish = !tower.locks && !tower.shield && tower.hp <= 50;
    const bool replace_attackers = tick >= 150 && tower.locks <= 2 && tower.hp <= 225 &&
        tick-last_tower_hit >= 15 && tower.shield <= 15;
    if ((!final_finish && !replace_attackers) || tower.hp <= 0 ||
        scout.hp <= 48 || distance(scout.pos,tower.pos) > 18 ||
        incoming_mortar_targets(scout,5)) return cancel();
    for (const Tank& ally : allies) {
        if (ally.id == scout.id || ally.hp <= 0) continue;
        if ((final_finish && distance(ally.pos,tower.pos) < (ally.role == "heavy" ? 14. : 16.)) ||
            plan_tower_shot(ally.pos,ally.role == "heavy",false).impact) return cancel();
    }
    for (const Tank& foe : enemies)
        if (!foe.shielded && foe.hp <= 16 && distance(scout.pos,foe.pos) < 3. &&
            clear_shot(scout.pos,foe.pos)) return cancel();
    if (!final_finish) {
        // Keep an interception which can stop an immediate home-tower
        // attacker. Distant chases must not replace all tower pressure.
        const Tower& home = towers[side];
        for (const Tank& foe : enemies) {
            if (foe.shielded || foe.role == "scout" ||
                distance(scout.pos,foe.pos) > 3.2 || !clear_shot(scout.pos,foe.pos)) continue;
            const bool siege = foe.role == "heavy"
                ? distance(foe.pos,home.pos) <= 11.5
                : distance(foe.pos,home.pos) <= 13.85 && clear_shot(foe.pos,home.pos);
            if (siege && (foe.hp <= 32 || home.hp <= 75)) return cancel();
        }
    }
    if (plan_tower_shot(scout.pos,false,true).impact) {
        lane = scout.pos;
        return true;
    }
    if (tick >= scout_finish_until || distance(scout.pos,scout_finish_bend) < .25 ||
        !clear_path(scout.pos,scout_finish_bend) || enemy_blocks_path(scout,scout_finish_bend)) {
        if (!first_firing_bend(scout,scout_finish_bend,true,true)) return cancel();
        scout_finish_until = tick + 12;
    }
    lane = scout_finish_bend;
    return true;
}

}  // namespace zcy
