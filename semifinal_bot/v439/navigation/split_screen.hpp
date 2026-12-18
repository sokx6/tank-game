#pragma once

#include "../bot.hpp"

namespace zcy {

// Let a nearby scout keep the runner pinned. Otherwise the front of
// our heavy and our scout can spend a whole reload marking the same car.
inline Vec Bot::split_screen(const Tank& tank, Vec drive, bool boost) {
    const Vec tower = towers[1-side].pos;
    const Vec forward = (tower-tank.pos).unit();
    const double start = distance(tank.pos,tower);
    if (tick > 130 || start <= 11.5 || start > 18.5 || tank.hp <= 24 ||
        towers[1-side].locks < 3) return drive;
    const Tank* scout = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "scout" && ally.hp > 24) scout = &ally;
    if (!scout) return drive;
    const bool passing = tick <= split_until;
    for (const Tank& other : enemies) {
        if (other.role != "assault") continue;
        // Do not disrupt a crossing that is already clearing itself.
        if (!passing && other.velocity.length() > .09) {
            screen_seen = -100;
            return drive;
        }
        screen_seen = tick;
        screen_pos = other.pos;
    }
    const Vec obstacle = screen_pos-tank.pos;
    if (tick-screen_seen > (passing ? 8 : 2) ||
        obstacle.length() > (passing ? 2.5 : 1.01) ||
        dot(obstacle,forward) < (passing ? -.45 : .25) ||
        distance(scout->pos,screen_pos) > 3.4) return drive;
    if (!passing && segment_distance(tank.pos-screen_pos,
            tank.pos+forward*1.25-screen_pos) >= .76) return drive;
    const Vec normal{-forward.y,forward.x};
    const double speed = next_move_speed(tank,boost);
    double best = -INF;
    Vec chosen = drive;
    for (int sign : {-1,1}) {
        for (double angle : {.42,.78,1.16,1.57,1.94}) {
            const Vec entry = forward*std::cos(angle) + normal*(sign*std::sin(angle));
            for (int leg : {3,5,7,9}) {
                Vec p = tank.pos;
                double h = tank.heading, closest = INF;
                bool blocked = false;
                for (int step=0; step<13; ++step) {
                    const Vec input = step < leg ? entry : (tower-p).unit();
                    const Vec q = drive_position(p,drive_step(input,h,std::max(2.5,speed-.05625*step)));
                    const double gap = segment_distance(p-screen_pos,q-screen_pos);
                    if (gap < .76 || segment_distance(p-scout->pos,q-scout->pos) < .76) {
                        blocked = true;
                        break;
                    }
                    if (step >= leg) closest = std::min(closest,gap);
                    p = q;
                }
                if (blocked || dot(p-screen_pos,forward) < .15) continue;
                const double score = 3*(start-distance(p,tower)) + std::min(1.25,closest)
                    + (passing ? dot(entry,screen_side) : 0.)
                    + (distance(p,tower) <= 11.5 ? 3. : 0.);
                if (score > best) { best = score; chosen = entry; }
            }
        }
    }
    if (best > -INF && !passing) {
        split_until = tick + 10;
        screen_side = chosen;
    }
    return chosen;
}

}  // namespace zcy
