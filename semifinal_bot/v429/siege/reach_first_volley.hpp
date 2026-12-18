#pragma once

#include "../bot.hpp"

namespace zcy {

// A heavy rounding an inside corner can alternate between two waypoints
// just outside tower range. Check the actual hull turn and wall slide
// through the first firing position while a scout holds the other lane.
inline Vec Bot::reach_first_volley(const Tank& tank, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    const double gap = distance(tank.pos,tower.pos);
    if (tick > 130 || tower.locks != 3 || tower.hp < 300 || tank.reload > 1 ||
        tank.hp <= 48 || gap <= 11.5 || gap > 12.6) return drive;
    bool marked = false;
    for (const Tank& foe : enemies) {
        if (distance(tank.pos,foe.pos) < 2.4) return drive;
        if (foe.role != "assault") continue;
        for (const Tank& ally : allies)
            if (ally.role == "scout" && distance(ally.pos,foe.pos) < 2.8 &&
                ally.hp > 24) marked = true;
    }
    if (!marked && reaching_volley != tick-1) return drive;
    // A gate can still open a better route. Keep a working gate approach
    // until the driver tries to undo the move it made on the previous tick.
    if (!covers.empty() && reaching_volley != tick-1 &&
        dot(tank.velocity,drive) >= -.07) return drive;
    const double speed = next_move_speed(tank,boost);
    const Vec forward = (tower.pos-tank.pos).unit();
    double best = INF;
    Vec choice = drive;
    for (int i=-2; i<24; ++i) {
        const Vec entry = i==-2 ? drive : i==-1 ? forward :
            Vec{std::cos(i*PI/12),std::sin(i*PI/12)};
        for (int leg : {3,6,12}) {
            double heading = tank.heading;
            Vec p = tank.pos;
            for (int j=0; j<12; ++j) {
                const Vec input = j<leg ? entry : (tower.pos-p).unit();
                const Vec q = drive_position(p,drive_step(input,heading,std::max(2.5,speed-.05625*j)));
                bool blocked = false;
                for (const auto* group : {&allies,&enemies})
                    for (const Tank& other : *group) {
                        if (other.id == tank.id) continue;
                        const Vec a = other.pos + other.velocity*std::min(3,j);
                        const Vec b = other.pos + other.velocity*std::min(3,j+1);
                        if (segment_distance(p-a,q-b) < .76 ||
                            segment_distance(p-other.pos,q-other.pos) < .76) blocked=true;
                    }
                if (blocked) break;
                p=q;
                const double reach = distance(tower.pos,p);
                if (reach > 11.5) continue;
                const double cost = j + 1 + 2*(reach-9.5);
                if (cost < best) { best = cost; choice = entry; }
            }
        }
    }
    if (best < INF) reaching_volley = tick;
    return choice;
}

}  // namespace zcy
