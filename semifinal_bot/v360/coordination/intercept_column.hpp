#pragma once

#include "../bot.hpp"

namespace zcy {

// When the heavy and assault enter together, don't turn away from the
// crossing just because the leading heavy is now closer. Meet the runner
// on our side of the passage while our other two vehicles attack.
inline ScoutCover Bot::intercept_column(const Tank& scout) {
    auto& mark = column_intercept;
    const bool tracking = tick - mark.seen <= 4;
    if (tick < 30 || tick > 130 || scout.hp <= 48 || towers[1-side].locks < 2 ||
        plan_tower_shot(scout.pos,false,true).impact || incoming_mortar_targets(scout,5))
        return {};
    const Tank *runner = nullptr, *heavy = nullptr;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "assault") runner = &enemy;
        if (enemy.role == "heavy") heavy = &enemy;
    }
    if (!runner || runner->shielded) return {};
    const Vec inward = towers[side].pos - runner->pos;
    const Vec offset = scout.pos - runner->pos;
    const double gap = offset.length();
    if (gap < 2.4 || gap > 15. || inward.length() > 21. ||
        dot(runner->velocity,inward.unit()) < -.08) return {};
    if (!tracking) {
        if (mark.start >= 0 || tick > 85 || allies.size() != 3 || scout.hp <= 80 ||
            !heavy || distance(heavy->pos,runner->pos) > 5. ||
            std::abs(heavy->pos.y-runner->pos.y) > 2.5 ||
            std::abs(offset.y) < 4. || dot(offset,inward.unit()) < 1. ||
            dot(runner->velocity,inward.unit()) < .08 ||
            distance(scout.pos,heavy->pos) < 2.5 || tick-runner_close < 20)
            return {};
        // A near firing lane is an immediate contribution to the race.
        // Do not exchange it for several reloads chasing another column.
        Vec station;
        double arrival = INF;
        if (nearby_firing_lane(scout,station,&arrival) && arrival <= 32.) return {};
        // A bend can hide a good tower lane from the direct-leg search.
        // Reserve the next three scout reloads when a route reaches it.
        if (first_firing_bend(scout,station,false,true,.8,&arrival) && arrival <= 45.) return {};
    } else if (tick-mark.start > 55 || dot(offset,inward.unit()) < -2.) return {};

    if (!tracking || tick-mark.planned >= 4 || distance(scout.pos,mark.bend) < .45 ||
        !clear_path(scout.pos,mark.bend)) {
        // Find the first projected contact we can reach. Sliding along
        // walls prevents a straight forecast from ending inside a void.
        Vec future = runner->pos;
        for (int dt=1; dt<=32; ++dt) {
            future = drive_position(future,runner->velocity);
            if (distance(future,scout.pos) <= .25*dt+1.) break;
        }
        const Vec inside = future + (towers[side].pos-future).unit()*.95;
        const Vec meet = clear_path(future,inside) ? inside : future;
        std::vector<int> gates;
        const Vec bend = clear_path(scout.pos,meet) ? meet :
            route(scout,runner,{},gates,&meet);
        if (distance(scout.pos,bend) < .10 || !clear_path(scout.pos,bend) ||
            distance(scout.pos,bend)+distance(bend,meet) > gap+3.5) return {};
        mark.bend = bend;
        mark.planned = tick;
    }
    if (!tracking) mark.start = tick;
    mark.seen = tick;
    // Use the normal avoidance planner for live projectiles. Once in
    // contact the existing pin and close-range firing routines take over.
    if (shots.empty() && artillery.empty() && !enemy_blocks_path(scout,mark.bend) &&
        std::none_of(allies.begin(),allies.end(),[&](const Tank& ally) {
            return ally.id != scout.id &&
                segment_distance(scout.pos-ally.pos,mark.bend-ally.pos) < .85;
        })) pin_tick = tick;
    return {runner,mark.bend};
}

}  // namespace zcy
