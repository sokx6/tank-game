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

    // A tower lane can exist throughout a shield. Keep it reserved only if
    // a round released at the end of this reload can reach the opening, or
    // there is too little time to turn back from the nearby enemy.
    const Tower& tower = towers[1-side];
    auto reserves_tower = [&](Vec from, int delay) {
        const TowerShot shot = plan_tower_shot(from, false, true, delay + 1);
        if (!shot.impact) return false;
        const Vec lane = shot.aim - from;
        const Vec mark = duel.aim - from;
        const int return_turn = int(std::ceil(std::abs(angle_difference(
            std::atan2(lane.y, lane.x), std::atan2(mark.y, mark.x))) / (PI / 5)));
        return tower.shield <= delay + shot.impact + return_turn;
    };
    double heading = tank.heading;
    Vec future = origin;
    if (reserves_tower(future, tank.reload - 1)) return;
    for (int step = 1; step < tank.reload; ++step) {
        const Vec next = drive_position(future,
            drive_step(direction,heading,next_move_speed(tank,boost)));
        bool blocked = false;
        for (const auto* group : {&allies, &enemies}) {
            for (const Tank& other : *group) {
                if (other.id == tank.id) continue;
                const Vec before = other.pos + other.velocity * step;
                const Vec after = other.pos + other.velocity * (step + 1);
                if (segment_distance(future - before, next - after) < .76)
                    blocked = true;
            }
        }
        if (!blocked) future = next;
        if (reserves_tower(future, tank.reload - 1)) return;
    }
    target = duel.aim;
}

}  // namespace zcy
