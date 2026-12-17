#pragma once

#include "../bot.hpp"

namespace zcy {

// If the other column is moving away, the scout can often reach a tower
// lane before catching an attacker. Stay on that route across brief gaps
// in shared vision. Keep the scout available for real close interceptions.
inline bool Bot::join_open_attack(const Tank& scout, const Tank* runner, Vec& lane) {
    const Tower& tower = towers[1-side];
    const Tower& home = towers[side];
    const bool committed = tick < support_until;
    const auto cancel = [&]() { support_until = -1; return false; };
    if (!tower.locks || scout.hp <= 32 || tick < 55 || incoming_mortar_targets(scout,5))
        return cancel();
    const Tank* heavy = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "heavy") heavy = &ally;
    const bool relief = tower.locks == 1 && (!runner || runner->hp <= 32) &&
        heavy && distance(heavy->pos,tower.pos) < 12. && home.hp >= 120;
    if (!committed && !relief) {
        if (tick > 130 || !runner || !heavy || runner->hp <= 48 || heavy->hp <= 32 ||
            distance(runner->pos,tower.pos) > 18 || distance(heavy->pos,tower.pos)>13 ||
            distance(scout.pos,tower.pos) > 17.5) return false;
    }
    bool split = false;
    for (const Tank& foe : enemies) {
        const Vec offset = foe.pos - scout.pos;
        const double gap = offset.length();
        const bool open = clear_shot(scout.pos,foe.pos) && !resource_blocks(scout.pos,foe.pos);
        if (gap < 2.1 || (gap < 4.5 && open && (foe.hp <= 32 || !relief)) ||
            (foe.role != "scout" && gap < 6 && foe.hp <= 16 && open)) return cancel();
        if (foe.role != "assault") continue;
        if (gap < 6.5 && open && distance(foe.pos,home.pos)<13.85 && !relief)
            return cancel();
        // Only start the crossing once the runner is actually leaving
        // the scout's lane. A concealed runner alone is not evidence.
        split = gap > 5 && std::abs(offset.y)>4. &&
            (dot(offset.unit(),foe.velocity) > .045 || !open);
    }
    if (!committed && !relief && !split) return false;
    if (plan_tower_shot(scout.pos,false,true).impact) {
        lane = scout.pos;
    } else {
        double eta = INF;
        if ((!nearby_firing_lane(scout,lane,&eta) || eta > 36) &&
            !first_firing_bend(scout,lane,true,true)) return cancel();
        if (enemy_blocks_path(scout,lane)) return cancel();
    }
    if (!committed) support_until = tick + (relief ? 55 : 45);
    return true;
}

}  // namespace zcy
