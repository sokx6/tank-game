#pragma once

#include "../bot.hpp"

namespace zcy {

// Given a head-on scout, check if two vehicles can pass side by side
// before the mouth of the corridor. The last point must put the heavy
// inside tower range. Do not retreat into the adjacent blind pocket.
inline Vec Bot::share_corridor(const Tank& heavy, Vec drive, bool boost) {
    const Tower& target = towers[1-side];
    const Vec offset = target.pos-heavy.pos;
    const double gap = offset.length();
    if (tick > 120 || gap <= 11.5 || gap > 17.5 || target.locks < 3 ||
        heavy.hp <= 48 || incoming_mortar_targets(heavy,5)) return drive;
    for (const auto& shot : shots) {
        const Vec p = shot.pos-heavy.pos;
        if (segment_distance(p,p+shot.dir*4.8) < 1.6) return drive;
    }
    const Vec forward{offset.x > 0 ? 1. : -1.,0.};
    if (std::abs(offset.y)>2.0) return drive;
    // A dodge can interrupt this manoeuvre briefly. Resume it only if
    // the remaining segment still clears the wall from the new pose.
    const bool active = tick <= corridor_until && tick-corridor_tick <= 4;
    if (!active) {
        const Tank* scout = nullptr;
        for (const auto& enemy : enemies) {
            const Vec relative = enemy.pos-heavy.pos;
            const double lead = dot(relative,forward);
            if (enemy.role == "scout" && lead >= 2.6 && lead <= 6. &&
                std::abs(relative.y) < .72 && dot(enemy.velocity,forward) < -.12 &&
                clear_shot(heavy.pos,enemy.pos)) scout = &enemy;
        }
        if (!scout) return drive;
        const double speed = next_move_speed(heavy,boost);
        double best = -INF;
        for (double dy : {-1.2, -1., -.85, -.7, .7, .85, 1., 1.2}) {
            const double y = heavy.pos.y+dy;
            const double lateral = std::abs(y-scout->pos.y);
            if (lateral < .85) continue;
            const Vec exit{target.pos.x-11.*forward.x,y};
            if (distance(exit,target.pos) > 11.45) continue;
            for (double run : {.8,1.25,1.75}) {
                const Vec turn{heavy.pos.x+run*forward.x,y};
                if (dot(exit-turn,forward) < 0 || !clear_path(heavy.pos,turn) ||
                    !clear_path(turn,exit)) continue;
                Vec p=heavy.pos;
                double heading=heavy.heading, clearance=INF;
                int steps=0;
                for (; steps<30 && distance(p,target.pos)>11.5; ++steps) {
                    const Vec aim = dot(turn-p,forward) > .1 ? turn : exit;
                    const Vec command = (aim-p).unit();
                    const Vec next = drive_position(p,drive_step(command,heading,
                        std::max(2.5,speed-.05625*steps)));
                    const Vec rival = scout->pos - forward*(.25*steps);
                    clearance = std::min(clearance,segment_distance(p-rival,next-rival+forward*.25));
                    p=next;
                }
                if (distance(p,target.pos)>11.5 || clearance<.79) continue;
                const double score = 6.*std::min(1.05,clearance)-steps;
                if (score>best) { best=score; corridor_turn=turn; corridor_exit=exit; }
            }
        }
        if (best == -INF) return drive;
        corridor_until = tick+30;
    }
    const Vec goal = dot(corridor_turn-heavy.pos,forward)>.1 ? corridor_turn : corridor_exit;
    if (!clear_path(heavy.pos,goal)) return drive;
    const Vec command = (goal-heavy.pos).unit();
    double yaw = heavy.heading;
    const Vec next = drive_position(heavy.pos,drive_step(command,yaw,next_move_speed(heavy,boost)));
    for (const auto* units : {&allies,&enemies}) {
        for (const auto& unit : *units) {
            if (unit.id == heavy.id) continue;
            if (segment_distance(heavy.pos-unit.pos,next-unit.pos-unit.velocity)<.76)
                return drive;
        }
    }
    corridor_tick = reaching_volley = tick;
    return command;
}

}  // namespace zcy
