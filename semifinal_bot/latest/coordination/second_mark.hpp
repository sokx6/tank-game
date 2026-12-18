#pragma once

// A visible knockout is a short window in which the other attacker has
// no escort. Losing vision in grass alone must not start that window.
inline ScoutCover Bot::second_mark(const Tank& scout, const Json& state) {
    const Tower& goal = towers[1-side];
    const Tower& home = towers[side];
    if (goal.locks == 0 || scout.hp <= 32) return {};
    const Tank* heavy = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role == "assault") {
            marked_assault_tick = tick;
            marked_assault_pos = foe.pos;
            second_mark_until = -1;
            return {};
        }
        if (foe.role == "heavy") heavy = &foe;
    }
    // Do not divert across the map. Enter only when the scout can close
    // most of the gap during reload or the tower's shield window.
    const double reach = 1.7 + .1 * scout.speed *
        std::min(24, std::max(scout.reload + 5, goal.shield + 6));
    if (marked_assault_tick == tick-1 && distance(scout.pos,marked_assault_pos) < 3.4 &&
        heavy && distance(scout.pos,heavy->pos) <= reach &&
        (home.hp >= goal.hp || heavy->hp <= 32)) {
        for (const auto& event : array(member(state,"fx"))) {
            const Json& kind = item(event,0);
            if (!kind.is<std::string>() || kind.get<std::string>() != "kill" ||
                int(number(item(event,1),side)) == side)
                continue;
            const Vec where{number(item(event,2)),number(item(event,3))};
            if (distance(where,marked_assault_pos) < .5) second_mark_until = tick + 78;
        }
    }
    if (tick >= second_mark_until || !heavy || heavy->shielded ||
        distance(home.pos,heavy->pos) > 11.5 || distance(scout.pos,heavy->pos) > 12.1)
        return {};
    // Preserve a working tower race. If alone, the scout must keep firing.
    bool covered = false;
    for (const auto& ally : allies)
        if (ally.id != scout.id && ally.hp > 16 &&
            plan_tower_shot(ally.pos,ally.role == "heavy",false).impact) covered = true;
    if (!covered || (goal.locks <= 1 && heavy->hp > 32) ||
        (goal.hp < home.hp && plan_tower_shot(scout.pos,false,true).impact)) return {};

    const double gap = distance(scout.pos,heavy->pos);
    if (gap <= 1.7 && clear_shot(scout.pos,heavy->pos) &&
        !resource_blocks(scout.pos,heavy->pos))
        return {heavy,scout.pos};
    Vec contact = heavy->pos + heavy->velocity*std::min(5.,gap*3.);
    if (!clear_path(heavy->pos,contact)) contact = heavy->pos;
    const Vec station = contact + (scout.pos-contact).unit()*1.05;
    if (clear_path(scout.pos,station)) return {heavy,station};
    if (tick - second_mark_seen >= 4 || distance(scout.pos,second_mark_goal) < .4 ||
        !clear_path(scout.pos,second_mark_goal)) {
        std::vector<int> gates;
        second_mark_goal = route(scout,heavy,{},gates,&contact);
        second_mark_seen = tick;
    }
    if (distance(scout.pos,second_mark_goal) < .1 && !clear_shot(scout.pos,contact))
        return {};
    return {heavy,second_mark_goal};
}
