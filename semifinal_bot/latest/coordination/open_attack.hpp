#pragma once

#include "../bot.hpp"

namespace zcy {

// The raised platform has two separate attack lanes. Take the open
// one before a long chase can pull the scout back across the bridge.
// In the grass corridor the blue scout can take the outer lane early.
// Red still checks that leaving the interception is worthwhile.
inline bool Bot::reinforce_siege(const Tank& scout, Vec& lane) {
    const bool platform = field_name == u8"云端·悬空平台";
    const bool corridor = field_name == u8"喻园·折线草廊";
    const bool lake = field_name == u8"东九·湖光";
    const bool gallery = field_name == u8"青年园·月下回廊";
    const bool storage = field_name == u8"拓竹·线材料仓";
    const bool roof = field_name == u8"光谷·屋顶花园";
    if (!platform && !corridor && !lake && !gallery && !storage && !roof) return false;
    const Tower& target = towers[1-side];
    const Tower& home = towers[side];
    const auto cancel = [&]() { reinforce_until = -1; return false; };
    if (scout.hp <= 32 || incoming_mortar_targets(scout, 5)) return cancel();
    const bool committed = tick < reinforce_until;
    const bool has_lane = plan_tower_shot(scout.pos, false, true).impact;
    if (!committed) {
        // On the split upper route a scout has to turn before it is
        // pulled back through the bend. Allow the hand-off after lock two.
        const bool split_lane = storage || roof || (corridor && side == 1);
        if (tick < 55 || tick > (split_lane ? 170 : 145) ||
            target.locks < (split_lane ? 1 : 2) ||
            distance(scout.pos, target.pos) > 21. || has_lane) return false;
        const bool needs_relief = std::none_of(allies.begin(), allies.end(), [&](const Tank& ally) {
            return ally.role == "heavy" && (!corridor || ally.hp > 16);
        });
        if (storage) {
            // The top lane can cost the runner two direct hits before
            // its next reload. Move up while it still has a firing lane.
            const bool runner_safe = std::any_of(allies.begin(), allies.end(), [](const Tank& ally) {
                return ally.role == "assault" && ally.hp > 48;
            });
            if (runner_safe) return false;
        } else if (roof) {
            // A scout returning to defend cannot replace the lost mortar
            // from the opposite roof. Rejoin on a deficit of more than a shot.
            if (home.hp + 16 >= target.hp) return false;
        } else if (!platform && !(corridor && side == 1) && !needs_relief) {
            if (!corridor) return false;
            const bool chasing = std::any_of(enemies.begin(), enemies.end(), [&](const Tank& foe) {
                return foe.role == "assault" && foe.hp > 48 && distance(foe.pos, scout.pos) < 5. &&
                    dot(foe.velocity, home.pos - foe.pos) > 0.;
            });
            const bool opening = target.hp == 300 && home.hp == 300 && !scout.shielded;
            if (!chasing || (!opening && home.hp + 16 >= target.hp)) return false;
        }
    }
    for (const Tank& foe : enemies) {
        if (foe.shielded || foe.hp > 16 || scout.reload > 2 || distance(scout.pos, foe.pos) > 3.)
            continue;
        if (clear_shot(scout.pos, foe.pos) && !resource_blocks(scout.pos, foe.pos)) return cancel();
    }
    if (has_lane) {
        lane = scout.pos;
        reinforce_refresh = -1;
    } else {
        if (!committed || tick >= reinforce_refresh || distance(scout.pos, reinforce_bend) < .3 ||
            !clear_path(scout.pos, reinforce_bend) || enemy_blocks_path(scout, reinforce_bend)) {
            double eta = INF;
            if (!first_firing_bend(scout, reinforce_bend, true, true, .8, &eta) ||
                eta > 55) return cancel();
            reinforce_refresh = tick + 12;
        }
        lane = reinforce_bend;
    }
    if (!committed) reinforce_until = tick + 55;
    return true;
}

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
