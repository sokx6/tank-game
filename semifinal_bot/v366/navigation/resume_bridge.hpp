#pragma once

#include "../bot.hpp"

namespace zcy {

// A tank can move every tick and still oscillate in the same square.
// At the first crossing, commit to one reachable corner for a few steps.
// Break immediately for a direct hit, a close opponent or an incoming shot.
inline Vec Bot::resume_bridge(const Tank& tank, Vec preferred, bool boost) {
    const Tower& goal = towers[1-side];
    // The old approach timer can span a burst or a brief interruption.
    // Discard the detour if the last six actual moves already cleared a cell.
    const bool moving = bridge_sample_count >= 7 &&
        distance(tank.pos,bridge_positions[(tick+1)%7]) >= 1.05;
    if (moving || assault_started_siege || goal.locks != 3 || tick < 55 || tick > 170 || tank.hp <= 32 ||
        distance(tank.pos,goal.pos) > 16.5 || !covers.empty() ||
        plan_tower_shot(tank.pos,false,false).impact) {
        crossing_exit_until = -1;
        return preferred;
    }
    if (tick >= crossing_exit_until) {
        if (assault_progress_tick < 0 || tick-assault_progress_tick < 12) return preferred;
        if (!finish_approach(tank,crossing_exit,true)) return preferred;
        crossing_exit_until = tick+10;
    }
    const Vec leg = crossing_exit - tank.pos;
    if (leg.length() < .18 || !clear_path(tank.pos,crossing_exit) ||
        enemy_blocks_path(tank,crossing_exit)) {
        crossing_exit_until = -1;
        return preferred;
    }
    if (incoming_mortar_targets(tank,6)) return preferred;
    for (const auto& e : enemies)
        if (distance(tank.pos,e.pos)<2.25 && clear_shot(tank.pos,e.pos)) return preferred;
    for (const auto& ally : allies)
        if (ally.id != tank.id && segment_distance(tank.pos-ally.pos,crossing_exit-ally.pos)<.8)
            return preferred;
    const double speed = next_move_speed(tank,boost);
    for (const auto& shot : shots) {
        const Vec start = shot.pos-tank.pos;
        if (segment_distance(start,start+shot.dir*4.8) < .55+.4*speed) return preferred;
    }
    return leg.unit()*std::min(1.,10*leg.length()/speed);
}

}  // namespace zcy
