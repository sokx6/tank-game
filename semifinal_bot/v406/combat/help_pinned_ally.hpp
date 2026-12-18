#pragma once

#include "../bot.hpp"

namespace zcy {

// Allied hulls don't stop direct rounds. Fire through our pinned runner
// when the nearby unshielded marker can be hit before the distant runner.
// Keep driving toward the assigned interception point.
inline DuelShot Bot::help_pinned_ally(const Tank& scout, Vec origin) const {
    if (tick > 150 || scout.reload > 2 || towers[1-side].locks != 3) return {};
    const Tank* ally = nullptr;
    const Tank* marker = nullptr;
    for (const Tank& unit : allies)
        if (unit.role == "assault") ally = &unit;
    for (const Tank& foe : enemies) {
        if (foe.role == "assault" && (distance(origin,foe.pos)<6. ||
            distance(foe.pos,towers[side].pos)<12.)) return {};
        if (foe.role == "scout" && !foe.shielded) marker = &foe;
    }
    if (!ally || !marker || ally->hp > 84 || distance(ally->pos,marker->pos)>1.18 ||
        distance(origin,marker->pos)>3.2 || plan_tower_shot(ally->pos,false,true).impact)
        return {};
    const auto shot = duel_shot(scout,origin,*marker);
    if (shot.impact>3 || !shot.damage || resource_blocks(origin,shot.aim,.02)) return {};
    return shot;
}

}  // namespace zcy
