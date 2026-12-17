#pragma once

#include "../bot.hpp"

namespace zcy {

// A runner can slip behind us while we are taking the outside of a
// corner. Catch it during the first shield if the rest of the team
// still has a tower lane. Stop trying once the runner has pulled away.
inline bool Bot::return_to_runner(const Tank& scout, Vec& goal, ScoutCover& chase) {
    const Tower& tower = towers[1-side];
    const Tower& home = towers[side];
    if (tick < 69 || tick > 168 || scout.hp <= 48 || tower.locks < 2 ||
        (tick-runner_close < 12 && runner_close >= 0)) return false;
    const bool resuming = tick-return_seen <= 7;
    if (!resuming && (return_start >= 0 || tick > 125)) return false;
    const Tank* runner = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role == "assault") runner = &foe;
    bool supported = false;
    for (const Tank& other : allies)
        if (other.id != scout.id && other.hp > 16 &&
            plan_tower_shot(other.pos,other.role=="heavy",true).impact) supported = true;
    if (!supported) return false;
    if (!runner) {
        if (!resuming || !clear_path(scout.pos,return_goal) ||
            distance(scout.pos,return_goal) < .35) return false;
        goal = return_goal;
        return true;
    }
    const Vec inward = home.pos - runner->pos;
    const double gap = distance(scout.pos,runner->pos);
    if (runner->shielded || gap < 2.1 || gap > 10.5 || inward.length() > 14.6 ||
        dot(runner->velocity,inward.unit()) < -.14) return false;
    const TowerShot shot = plan_tower_shot(scout.pos,false,true);
    if (shot.impact && tower.shield <= shot.impact && scout.reload <= 2 &&
        tower.hp - 75*tower.locks <= 10) return false;
    if (shot.impact && gap > 6. && tower.shield < 16) return false;
    if (!resuming) {
        return_start = tick;
        return_health = runner->hp;
    }
    if (tick-return_start > 36 && runner->hp >= return_health) return false;
    if (tick-return_turn >= 4 || distance(scout.pos,return_goal) < .4 ||
        !clear_path(scout.pos,return_goal)) {
        Vec target = runner->pos;
        for (int dt : {12,8,4}) {
            const Vec future = runner->pos + runner->velocity*dt;
            if (clear_path(runner->pos,future)) { target = future; break; }
        }
        const Vec gap_side = target + (scout.pos-target).unit()*.85;
        if (clear_path(target,gap_side) && clear_path(scout.pos,gap_side))
            return_goal = gap_side;
        else {
            std::vector<int> gates;
            return_goal = route(scout,runner,{},gates,&target);
        }
        return_turn = tick;
    }
    if (distance(scout.pos,return_goal) < .1) return false;
    return_seen = tick;
    chase = {runner,return_goal};
    return true;
}

}  // namespace zcy
