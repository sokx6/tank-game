#pragma once

// A runner can turn back into its own half while its partner stays on our
// tower. Intercept the exposed gun without dropping a close runner or a
// phase-ending shot. Only chase while the other two tanks can keep pushing.
inline ScoutCover Bot::intercept_mortar(const Tank& scout) {
    const Tower& target = towers[1-side];
    const Vec home = towers[side].pos;
    if (!target.locks || tick < 38 || scout.hp <= 32) return {};
    const Tank *heavy = nullptr, *runner = nullptr;
    for (const Tank& foe : enemies) {
        if (foe.role == "heavy") heavy = &foe;
        if (foe.role == "assault") runner = &foe;
    }
    if (!heavy || heavy->shielded || distance(heavy->pos,home) > 11.5) return {};
    const bool tracking = tick - mortar_contact <= 2;
    const double gap = distance(scout.pos,heavy->pos);
    if (gap > (tracking ? 5.5 : 3.75)) return {};
    if (runner && (distance(scout.pos,runner->pos) <= 3.5 ||
        (distance(home,runner->pos) < 14.0 && runner->hp <= 32))) return {};
    if (plan_tower_shot(scout.pos,false,true).impact &&
        (target.hp - 75*target.locks <= 10 || target.hp < towers[side].hp)) return {};
    bool supported = false;
    for (const Tank& ally : allies) {
        if (ally.id == scout.id || ally.hp <= 16) continue;
        if (distance(ally.pos,target.pos) < 15.0 ||
            plan_tower_shot(ally.pos,ally.role == "heavy",true).impact) supported = true;
    }
    if (!supported || (!scout.shielded && !scout.skill_ready && incoming_mortar_targets(scout,4)))
        return {};
    if (tick - mortar_contact > 16 || heavy->hp < mortar_health) mortar_progress = tick;
    if (tick - mortar_progress > 32) return {};
    const Vec future = heavy->pos + heavy->velocity * clamp(3*(gap-1.),0.,6.);
    Vec goal = clear_path(heavy->pos,future) ? future : heavy->pos;
    if (!clear_path(scout.pos,goal)) goal = heavy->pos;
    if (!clear_path(scout.pos,goal)) return {};
    for (const Tank& ally : allies)
        if (ally.id != scout.id && segment_distance(scout.pos-ally.pos,goal-ally.pos) < .8)
            return {};
    mortar_contact = tick;
    mortar_health = heavy->hp;
    if (shots.empty() && !incoming_mortar_targets(scout,5)) pin_tick = tick;
    return {heavy,goal};
}
