#pragma once

#include "../bot.hpp"

namespace zcy {

// A failed translation into grass does not locate the hidden vehicle.
// First get clear of the grass edge, then pass the last visible contact
// along a parallel lane. Only use this to resume a blocked tower approach.
inline Vec Bot::skirt_grass(const Tank& tank, Vec drive, bool boost) {
    auto& plan = grass_pass;
    const auto cancel = [&]() { plan.until = -1; return drive; };
    const Vec tower = towers[1-side].pos;
    const double range = distance(tank.pos, tower);
    if (range <= 11.5 || range > 18.5 || tick > 180 || tank.hp <= 16 ||
        grass.empty() || incoming_mortar_targets(tank, 5)) return cancel();
    for (const Shot& shot : shots) {
        const Vec p = shot.pos - tank.pos;
        if (segment_distance(p,p+shot.dir*4.8) < 1.3) return cancel();
    }
    if (tick >= plan.until) {
        if (stalled_ticks[tank.id] < 4 || heavy_blocked_steps < 2 ||
            heavy_intent.tick != tick-1 || distance(heavy_intent.start,tank.pos) > .02 ||
            distance(heavy_intent.end,tank.pos) < .12) return drive;
        double best = 0;
        for (const auto& entry : last_seen_enemy) {
            const History& seen = entry.second;
            if (seen.tick >= tick || tick-seen.tick > 24 || distance(seen.pos,tank.pos) > 1.8)
                continue;
            for (const Rect& r : grass) {
                const auto clamp_to_edge = [&](Vec p) {
                    return Vec{clamp(p.x,r.x,r.x+r.w),clamp(p.y,r.y,r.y+r.h)};
                };
                const Vec edge = clamp_to_edge(tank.pos);
                const Vec away = tank.pos-edge;
                if (away.length() < .01 || away.length() > .65 ||
                    distance(seen.pos,clamp_to_edge(seen.pos)) > .55 ||
                    dot(heavy_intent.end-tank.pos,away.unit()) >= -.04) continue;
                const Vec normal = away.unit();
                const Vec parallel{-normal.y,normal.x};
                const Vec along = parallel*(dot(parallel,tower-tank.pos) > 0 ? 1. : -1.);
                const double lead = dot(seen.pos-tank.pos,along);
                if (lead < -.2) continue;
                for (double offset : {.92,.80,.68,.59,.50}) {
                    const Vec bend = edge + normal * offset;
                    const Vec exit = bend + along*(std::max(0.,lead)+1.1);
                    if (!clear_path(tank.pos,bend) || !clear_path(bend,exit)) continue;
                    const double gain = range-distance(exit,tower);
                    if (gain < .55 || gain + offset <= best) continue;
                    best = gain + offset;
                    plan = {bend,exit,tick+19,false};
                }
            }
        }
        if (best == 0) return drive;
        unpin_path.clear();
    }
    if (distance(tank.pos,plan.exit) < .25) return cancel();
    const Vec along = (plan.exit-plan.turn).unit();
    const Vec to_turn = plan.turn-tank.pos;
    if ((to_turn-along*dot(to_turn,along)).length() < .06) plan.aligned = true;
    const Vec delta = (plan.aligned ? plan.exit : plan.turn)-tank.pos;
    if (!clear_path(tank.pos,tank.pos+delta)) return cancel();
    const double speed = next_move_speed(tank,boost);
    const Vec command = delta.unit()*std::min(1.,10*delta.length()/speed);
    double yaw = tank.heading;
    const Vec next = drive_position(tank.pos,drive_step(command,yaw,speed));
    for (const auto* group : {&allies,&enemies})
        for (const auto& unit : *group)
            if (unit.id != tank.id &&
                segment_distance(tank.pos-unit.pos,next-unit.pos-unit.velocity) < .76) return cancel();
    return command;
}

}  // namespace zcy
