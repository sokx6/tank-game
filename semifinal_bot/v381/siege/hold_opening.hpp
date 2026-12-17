#pragma once

#include "../bot.hpp"

namespace zcy {

// An unshielded scout at our back can bait the assault into spending a
// full reload just before a tower shield expires. Use the flight time
// and turret turn to check whether the next tower volley would be lost.
inline bool Bot::hold_opening(const Tank& runner, const Tank* foe, Vec origin,
                              const TowerShot& shot, const DuelShot& duel) const {
    const Tower& tower = towers[1-side];
    if (!shot.impact || !tower.shield || tower.shield <= shot.impact ||
        tower.locks > 2 || runner.burst || !foe || foe->role != "scout" ||
        foe->shielded || !duel.impact || foe->hp <= duel.damage ||
        (distance(origin,tower.pos) > 6. && (tower.locks || !runner.skill_ready ||
            distance(origin,foe->pos) < 2.5 || runner.hp <= 32))) return false;
    const int release = tower.shield - shot.impact + 1;
    const int ready = std::max(1,runner.reload);
    if (release >= ready + 15 || ready > release+1) return false;
    // Preserve a two-hit elimination and leave a blocked lane to the
    // ordinary contact logic. A healthy marker cannot be removed in time.
    if (runner.skill_ready && foe->hp <= 2*duel.damage) return false;
    if (!plan_tower_shot(origin,false,true,release).impact) return false;
    const Vec a = shot.aim - origin, b = duel.aim - origin;
    const double turn = std::abs(angle_difference(std::atan2(a.y,a.x),std::atan2(b.y,b.x)));
    const int recovery = int(std::ceil(turn/(PI/5.)));
    const int delay = ready + 15 - release;
    return delay >= 5 || recovery+ready >= release;
}

}  // namespace zcy
