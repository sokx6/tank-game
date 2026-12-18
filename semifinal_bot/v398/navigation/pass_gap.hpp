#pragma once

#include "../bot.hpp"

namespace zcy {

// A pursuing scout can pin the runner against a jamb before the usual
// stuck detector fires. Line up with the opening while there is turning room.
inline Vec Bot::pass_gap(const Tank& tank, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    if (tower.locks < 2 || tick > 155 || assault_started_siege ||
        plan_tower_shot(tank.pos,false,true).impact || incoming_mortar_targets(tank,5))
        return drive;
    // Finish the turn out of the opening before resuming the long route.
    if (tick < gap_deadline && dot(tank.pos-gap_exit,gap_forward) >= -.12 &&
        clear_path(tank.pos,gap_lane) && !enemy_blocks_path(tank,gap_lane) &&
        distance(tank.pos,gap_lane) > .12 && shots.empty())
        return (gap_lane-tank.pos).unit();
    if (tick < gap_deadline && dot(tank.pos-gap_exit,gap_forward) < -.12 &&
        distance(tank.pos,gap_exit) < 1.75 && clear_path(tank.pos,gap_exit) &&
        !enemy_blocks_path(tank,gap_exit) && shots.empty())
        return (gap_exit-tank.pos).unit();
    const Tank* marker = nullptr;
    for (const auto& foe : enemies)
        if (foe.role == "scout" && distance(foe.pos,tank.pos) < 2.1) marker = &foe;
    if (!marker || !clear_shot(tank.pos,marker->pos)) return drive;
    const Vec lead = tank.pos-marker->pos;
    const Vec to_goal = (tower.pos-tank.pos).unit();
    const double speed = next_move_speed(tank,boost);
    for (Vec axis : {Vec{1.,0.}, Vec{-1.,0.}, Vec{0.,1.}, Vec{0.,-1.}}) {
        if (dot(axis,to_goal) < .55 || dot(axis,lead) < .56 ||
            std::abs(dot(axis,lead)) < .7*lead.length()) continue;
        // A marker stranded behind another corner cannot follow straight
        // into the passage. Keep the normal route to the nearer firing lane.
        if (!clear_path(marker->pos,marker->pos+axis*.62)) continue;
        const Vec across{-axis.y,axis.x};
        const auto edge = [&](const Rect& wall, Vec dir) {
            return dot(Vec{wall.x+.5*wall.w,wall.y+.5*wall.h}-tank.pos,dir)
                + .5*(std::abs(dir.x)*wall.w + std::abs(dir.y)*wall.h);
        };
        for (const auto& left : obstacles) {
            const double low = edge(left,across);
            if (low < -1.1 || low > .1 || edge(left,axis) < -.4 || edge(left,axis*(-1)) < -3.) continue;
            for (const auto& right : obstacles) {
                const double high = -edge(right,across*(-1));
                if (high-low < .9 || high-low > 1.15) continue;
                const double entry = -std::min(edge(left,axis*(-1)),edge(right,axis*(-1)));
                const double end = std::min(edge(left,axis),edge(right,axis));
                if (entry > 3. || end < -.38 || end-entry < .7 || end > 5.) continue;
                const double shift = .5*(low+high);
                const Vec center = tank.pos + across*shift;
                const Vec exit = center + axis*(end+.42);
                if (!free_point(exit) || !clear_path(center,exit)) continue;
                Vec cmd = (axis*std::max(.18,entry-.42) + across*shift).unit();
                // Straighten before the hull reaches the mouth. Keep the
                // current line if we already fit, even when reversing.
                if (std::abs(shift) <= .07) cmd = axis;
                double heading = tank.heading;
                const Vec next = drive_position(tank.pos,drive_step(cmd,heading,speed));
                if (dot(next-tank.pos,axis) < -.01) continue;
                for (const auto& shot : shots) {
                    Vec p = shot.pos-tank.pos;
                    if (segment_distance(p,shot.pos+shot.dir*2.4-next) < .72) return drive;
                }
                for (const auto* group : {&allies,&enemies}) {
                    for (const auto& other : *group) {
                        if (other.id == tank.id || other.id == marker->id) continue;
                        if (segment_distance(tank.pos-other.pos,exit-other.pos) < .85) return drive;
                    }
                }
                if (tick >= gap_deadline || distance(exit,gap_exit) > .4) {
                    gap_deadline = -1;
                    for (int step = 1; step <= 18 && gap_deadline < 0; ++step) {
                        for (double angle : {0.,.14,-.14,.25,-.25,.38,-.38,.55,-.55,.7,-.7}) {
                            Vec p = exit + (axis*std::cos(angle)+across*std::sin(angle))*(.25*step);
                            if (!clear_path(exit,p) || !plan_tower_shot(p,false,false).impact) continue;
                            gap_exit = exit;
                            gap_forward = axis;
                            gap_lane = p;
                            gap_deadline = tick + int(4.*distance(tank.pos,exit)) + step + 5;
                            break;
                        }
                    }
                }
                return cmd;
            }
        }
    }
    return drive;
}

}  // namespace zcy
