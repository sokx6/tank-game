#pragma once

#include "../bot.hpp"

namespace zcy {

// Two full heavy hits leave eleven points in a fresh tower phase.
// After both assaults fall, spend the respawn window getting the scout
// to the tower when pursuing a healthy heavy would cost several reloads.
inline bool Bot::join_lone_heavy(const Tank& scout, const Json& state) {
    const Tower& target = towers[1-side];
    const auto cancel = [&]() { partner_until = -1; return false; };
    if (scout.hp <= 32 || target.locks == 0 || tick < 90 ||
        distance(scout.pos,target.pos) > 21.) return cancel();
    const Tank* partner = nullptr;
    for (const auto& ally : allies) {
        if (ally.role == "assault") return cancel();
        if (ally.role == "heavy") partner = &ally;
    }
    if (!partner || !plan_tower_shot(partner->pos,true,false).impact) return cancel();
    for (const auto& foe : enemies) {
        if (foe.role == "assault") return cancel();
        if (foe.role == "heavy" && foe.hp <= 32 && distance(foe.pos,scout.pos) < 4. &&
            clear_shot(scout.pos,foe.pos)) return cancel();
    }
    if (tick < partner_until) return true;
    // Losing sight in grass is not a knockout. Match the public event
    // against the location of the assault we saw on the preceding tick.
    if (marked_assault_tick != tick-1 || distance(scout.pos,marked_assault_pos)>3.5 ||
        target.hp - 75.*target.locks <= 32.) return false;
    for (const auto& event : array(member(state,"fx"))) {
        const auto& kind = item(event,0);
        if (!kind.is<std::string>() || kind.get<std::string>() != "kill" ||
            int(number(item(event,1),side)) != 1-side) continue;
        const Vec where{number(item(event,2)),number(item(event,3))};
        if (distance(where,marked_assault_pos) > .55) continue;
        partner_until = tick + 60;
        second_mark_until = -1;
        return true;
    }
    return false;
}

}  // namespace zcy
