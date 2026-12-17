#pragma once

// When both attackers are returning, chasing their pursuers can leave
// the last tower HP untouched. Restore a real firing lane during that
// window. The ordinary movement and fire planners still evade shots,
// counterattack obstructions and take immediately useful eliminations.
inline bool Bot::restore_scout_pressure(const Tank& scout, Vec& lane) {
    const Tower& tower = towers[1-side];
    const auto cancel = [&]() { scout_finish_until = -1; return false; };
    if (tower.locks || tower.shield || tower.hp <= 0 || tower.hp > 50 ||
        scout.hp <= 48 || distance(scout.pos,tower.pos) > 18 ||
        incoming_mortar_targets(scout,5)) return cancel();
    for (const Tank& ally : allies) {
        if (ally.id == scout.id || ally.hp <= 0) continue;
        if (distance(ally.pos,tower.pos) < (ally.role == "heavy" ? 14. : 16.) ||
            plan_tower_shot(ally.pos,ally.role == "heavy",false).impact) return cancel();
    }
    for (const Tank& foe : enemies)
        if (!foe.shielded && foe.hp <= 16 && distance(scout.pos,foe.pos) < 3. &&
            clear_shot(scout.pos,foe.pos)) return cancel();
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
