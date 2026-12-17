#pragma once

#include "../bot.hpp"

namespace zcy {

// The turret turns by at most 36 degrees per tick. Use the last part of a
// reload to face the same close opponent the firing planner selected.
// This changes aim only. Release and skill decisions still use the normal
// tower, cover and duel checks on the next loaded observation.
inline void Bot::prepare_reload_aim(const Tank& tank, Vec origin, Vec direction,
                                     bool boost, const DuelShot& duel, Vec& target) const {
    const int turn_ticks = int(std::ceil(PI / (PI / 5.0)));
    if (tank.reload < 2 || tank.reload > turn_ticks + 1 || duel.damage <= 0 ||
        duel.target_id < 0) return;
    const Tank* enemy = nullptr;
    for (const Tank& other : enemies)
        if (other.id == duel.target_id) enemy = &other;
    if (!enemy || enemy->shielded || distance(origin,enemy->pos) >= 5.5 ||
        !clear_shot(origin,duel.aim) || resource_blocks(origin,duel.aim)) return;

    // A turn toward a passing enemy must not delay an imminent tower volley.
    // Check the actual proposed drive, including heading and terrain, until
    // this reload finishes. The current launch point was checked by the caller.
    double heading = tank.heading;
    Vec future = origin;
    for (int step = 1; step < tank.reload; ++step) {
        future = drive_position(future, drive_step(direction,heading,next_move_speed(tank,boost)));
        if (plan_tower_shot(future,false,true).impact) return;
    }
    target = duel.aim;
}

}  // namespace zcy
