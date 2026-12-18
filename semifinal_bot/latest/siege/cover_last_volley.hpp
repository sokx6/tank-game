#pragma once

#include "../bot.hpp"

namespace zcy {

// A respawn on the last tower phase may be too late to help the pair
// already attacking. Use the returning vehicle to intercept the last
// direct volley and fire at the attacker instead of leaving home exposed.
inline Vec Bot::cover_last_volley(const Tank& tank, Vec drive, bool boost) const {
    const Tower& home=towers[side];
    const Tower& target=towers[1-side];
    if (home.locks || target.locks || home.hp>75 || target.hp>75 ||
        distance(tank.pos,home.pos)>6.6 || distance(tank.pos,target.pos)<20.) return drive;
    bool direct=false, heavy=false;
    for (const Tank& ally : allies) {
        if (ally.id==tank.id) continue;
        if (ally.role=="heavy") {
            heavy=plan_tower_shot(ally.pos,true,false).impact>0;
        } else {
            direct=plan_tower_shot(ally.pos,false,true).impact>0;
        }
    }
    if (!heavy || !direct) return drive;
    // At 75 HP the pair need two heavy rounds, or one heavy and five
    // scout hits. Keep moving forward if we can join the next cycle.
    const double earliest=(distance(tank.pos,target.pos)-13.85)/.3625+10;
    if (earliest<=target.shield+15) return drive;
    Vec choice=drive;
    double best=-INF;
    for (const Tank& foe : enemies) {
        if (foe.role=="heavy" || distance(foe.pos,home.pos)>7. ||
            !clear_shot(foe.pos,home.pos)) continue;
        const Vec axis=(foe.pos-home.pos).unit();
        const Vec screen=home.pos+axis*1.8;
        if (!free_point(screen) || !clear_path(tank.pos,screen)) continue;
        const Vec d=screen-tank.pos;
        const double step=.1*next_move_speed(tank,boost);
        const Vec command=d.unit()*std::min(1.,d.length()/step);
        double h=tank.heading;
        const Vec next=drive_position(tank.pos,drive_step(command,h,10*step));
        const double loss=distance(next,screen);
        const double value=(foe.role=="assault" ? 16. : 10.)-loss;
        if (value>best) { best=value; choice=command; }
    }
    return choice;
}

}  // namespace zcy
