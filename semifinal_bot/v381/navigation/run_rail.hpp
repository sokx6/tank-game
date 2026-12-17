#pragma once

#include "../bot.hpp"

namespace zcy {

// Avoid being squeezed between a crossing scout and the edge of a passage.
// Pick a line along the far wall while we can still turn, and keep the hull
// parallel until clear of the crossing. Recheck moving traffic every tick.
inline Vec Bot::run_rail(const Tank& tank, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    if (tick < 30 || tick > 130 || tower.locks < 3 || assault_started_siege ||
        tank.hp <= 24 || plan_tower_shot(tank.pos,false,true).impact ||
        incoming_mortar_targets(tank,6)) {
        pass_line.until = -1;
        return drive;
    }
    const double forward = tower.pos.x > tank.pos.x ? 1. : -1.;
    const Tank* scout = nullptr;
    for (const Tank& enemy : enemies)
        if (enemy.role == "scout") scout = &enemy;
    if (!scout || tick-pass_line.last_move > 3 || stalled_ticks[tank.id] >= 2)
        pass_line.until = -1;
    if (!scout) return drive;
    const Vec gap = scout->pos-tank.pos;
    const double lead = gap.x*forward;
    if (lead < -.95 || gap.length() > 9.) {
        pass_line.until = -1;
        return drive;
    }
    // Use the same steering law to verify the approach and to drive it.
    const auto steer = [forward](Vec pos,Vec exit) {
        const Vec d = exit-pos;
        const double run = std::min(std::abs(d.x),std::max(.35,3.5*std::abs(d.y)));
        return Vec{run*forward,d.y};
    };
    if (tick >= pass_line.until) {
        if (lead < 1.65 || std::abs(gap.y) < .5 || std::abs(gap.y) > 3. ||
            (!scout->shielded && scout->velocity.x*forward > -.09) ||
            !clear_shot(tank.pos,scout->pos) || std::abs(tank.velocity.x) < .1 ||
            tank.velocity.x*forward < 0. || stalled_ticks[tank.id] >= 2) return drive;
        // If two hostile hulls can contest the same opening, do not
        // replace the existing multi-vehicle avoidance with a 1v1 line.
        for (const Tank& unit : enemies)
            if (unit.role == "assault" && distance(unit.pos,tank.pos) < 4. &&
                clear_shot(tank.pos,unit.pos)) return drive;
        const double speed = next_move_speed(tank,boost);
        const auto passes = [&](Vec exit, double cut) {
            Vec runner = tank.pos, marker = scout->pos;
            double heading = tank.heading, chase = scout->heading;
            for (int step = 0; step < 24; ++step) {
                const Vec course = steer(runner,exit).unit();
                const Vec chase_goal = runner + Vec{forward*cut,0};
                const Vec next = drive_position(runner,drive_step(course,heading,
                    std::max(2.5,speed-.05625*step)));
                const Vec rival = drive_position(marker,drive_step((chase_goal-marker).unit(),chase,
                    std::max(2.5,scout->speed-.05625*(step+1))));
                if (segment_distance(runner-marker,next-rival) < .76) return false;
                runner = next;
                marker = rival;
                if ((runner.x-marker.x)*forward > .9) return true;
                if ((exit.x-runner.x)*forward < .12) break;
            }
            return false;
        };
        // Validate both the merge and the straight stretch past the marker.
        // A dead end across the next corner is worse than the usual dodge.
        const double sign = gap.y > 0 ? 1. : -1.;
        const double length = std::min(lead + 1.,5.75);
        double best = -INF;
        for (const Rect& r : obstacles) {
            const double start = ((forward > 0 ? r.x : r.x+r.w) - tank.pos.x)*forward;
            if (start > lead || start + r.w < .5) continue;
            const double y = sign > 0 ? r.y+r.h+.40 : r.y-.40;
            const double shift = (tank.pos.y-y)*sign;
            if (shift < -.025 || shift > 2.4 || shift > lead*.72 ||
                (scout->pos.y-y)*sign < 1.02) continue;
            const double merge = std::min(length-.5,std::max(.6,3.5*shift));
            const Vec bend{tank.pos.x+forward*merge,y};
            const Vec end{tank.pos.x+forward*length,y};
            if (!clear_path(tank.pos,bend) || !clear_path(bend,end) ||
                distance(end,tower.pos) > distance(tank.pos,tower.pos)-.6) continue;
            const double clearance = std::min(2.,(scout->pos.y-y)*sign);
            const double score = clearance - .35*shift;
            if (score > best && passes(end,0.) && passes(end,.65)) {
                best=score;
                pass_line.exit=end;
            }
        }
        if (best == -INF) return drive;
        pass_line.until = tick+int(std::ceil(length*4))+4;
    }
    const Vec delta = pass_line.exit-tank.pos;
    if (delta.x*forward < .12 || std::abs(delta.y) > 2.5) {
        pass_line.until = -1;
        return drive;
    }
    const Vec bend = tank.pos+steer(tank.pos,pass_line.exit);
    if (!clear_path(tank.pos,bend) || !clear_path(bend,pass_line.exit)) return drive;
    const Vec command = (bend-tank.pos).unit();
    double yaw = tank.heading;
    const Vec next = drive_position(tank.pos,drive_step(command,yaw,next_move_speed(tank,boost)));
    for (const Shot& shot : shots) {
        const Vec a = shot.pos-tank.pos;
        if (segment_distance(a,shot.pos+shot.dir*2.4-next) < .72) return drive;
    }
    for (const auto* group : {&allies,&enemies})
        for (const Tank& unit : *group)
            if (unit.id != tank.id &&
                segment_distance(tank.pos-unit.pos,next-unit.pos-unit.velocity) < .76) return drive;
    pass_line.last_move = tick;
    return command;
}

}  // namespace zcy
