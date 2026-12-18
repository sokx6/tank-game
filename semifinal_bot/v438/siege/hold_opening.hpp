#pragma once

#include "../bot.hpp"

namespace zcy {

// The target can be hidden for the last few steps around a corner.
// Spending a double shot on a healthy scout now forfeits the next
// tower volley even if the wall only blocks this tick's ray.
inline bool Bot::save_corner_burst(const Tank& runner, Vec origin, const DuelShot& duel) const {
    const Tower& tower=towers[1-side];
    if (runner.burst || !runner.skill_ready || runner.reload>1 || runner.hp<=16 ||
        tower.locks!=1 || tower.shield<=0 || tower.shield>16 ||
        distance(origin,tower.pos)>=13.85 || duel.impact<2) return false;
    for (const Tank& enemy:enemies) {
        if (enemy.id!=duel.target_id || enemy.role!="scout" ||
            enemy.hp<=2*duel.damage || distance(origin,enemy.pos)<=2.45) continue;
        Vec bend;
        double arrival;
        return first_firing_bend(runner,bend,false,true,.8,&arrival) &&
               distance(runner.pos,bend)<2.75 && arrival<=tower.shield+2;
    }
    return false;
}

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
