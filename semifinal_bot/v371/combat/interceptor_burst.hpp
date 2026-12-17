#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout can consume an entire tower phase by staying on the runner.
// Use the double at first-sweep contact instead of saving it until the
// runner is nearly dead. Do not spend it across an imminent tower lane.
inline bool Bot::burst_at_interceptor(const Tank& tank, Vec origin, Vec direction,
                                      bool boost, const DuelShot& shot) const {
    if (tank.role != "assault" || !tank.skill_ready || tank.burst || tank.reload > 1 ||
        shot.target_id < 0 || shot.impact != 1 || shot.damage <= 0) return false;
    const Tank* marker = nullptr;
    for (const Tank& foe : enemies)
        if (foe.id == shot.target_id) marker = &foe;
    if (!marker || marker->role != "scout" || marker->shielded ||
        marker->hp <= shot.damage || distance(origin,marker->pos) > 1.7 ||
        !threatens_sieger(*marker,tank) || resource_blocks(origin,shot.aim,.02)) return false;
    // A scout already escaping along the gun line need not be chased.
    if (dot(marker->velocity-tank.velocity,(marker->pos-tank.pos).unit()) > .12)
        return false;
    const Tower& tower = towers[1-side];
    const auto competes_with_tower = [&](Vec point,int release) {
        const TowerShot lane = plan_tower_shot(point,false,false);
        return lane.impact && tower.shield <= release + lane.impact;
    };
    if (competes_with_tower(origin,1)) return false;
    double heading = tank.heading;
    Vec future = origin;
    // A single round would reload in fifteen ticks. If a clear shot on
    // the tower is reachable sooner, keep the skill for that volley.
    for (int step=1;step<15;++step) {
        const Vec next=drive_position(future,drive_step(direction,heading,next_move_speed(tank,boost)));
        if (enemy_blocks_path(tank,next)) break;
        future=next;
        if (competes_with_tower(future,step+1)) return false;
    }
    return true;
}

}  // namespace zcy
