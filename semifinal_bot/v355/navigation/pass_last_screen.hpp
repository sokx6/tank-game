#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout waiting just outside an exit can block both rounds even
// after the runner has crossed. Choose the free shoulder before contact
// and return to the regular tower lane once we have passed the scout.
inline Vec Bot::pass_last_screen(const Tank& tank, Vec drive, bool boost) {
    const Tower& tower=towers[1-side];
    if (tower.locks || tower.shield || tower.hp>48 || tank.hp<=48 ||
        incoming_mortar_targets(tank,6)) return drive;
    const double speed=next_move_speed(tank,boost);
    const auto follow=[&]() {
        const Vec d=screen_exit-tank.pos;
        return d.unit()*std::min(1.,10*d.length()/speed);
    };
    for (const auto& shot : shots) {
        const Vec p=shot.pos-tank.pos;
        if (segment_distance(p,p+shot.dir*2.4)<.86) return drive;
    }
    if (tick<screen_deadline && distance(tank.pos,screen_exit)>.15 &&
        clear_path(tank.pos,screen_exit) && !enemy_blocks_path(tank,screen_exit))
        return follow();
    const Vec forward=(tower.pos-tank.pos).unit();
    const double gap=distance(tower.pos,tank.pos);
    if (tick<screen_deadline+3 || gap<8 || gap>13.85 || !tank.skill_ready ||
        tank.reload>5 || plan_tower_shot(tank.pos,false,true).impact) return drive;
    bool partner=false;
    for (const auto& ally : allies)
        if (ally.role=="scout" && plan_tower_shot(ally.pos,false,true).impact)
            partner=true;
    if (!partner) return drive;
    for (const auto& marker : enemies) {
        const Vec rel=marker.pos-tank.pos;
        if (marker.role!="scout" || marker.hp<=48 || rel.length()<2.1 ||
            rel.length()>4.1 || dot(rel,forward)<1.8 ||
            dot(marker.velocity,forward)>-.08) continue;
        const Vec normal{-forward.y,forward.x};
        const double offset=dot(rel,normal);
        const Vec across=offset>0 ? normal*(-1.) : normal;
        double best=0;
        for (double along : {1.9,2.4,2.9}) for (double width : {2.2,1.7,2.7}) {
            const Vec p=tank.pos+forward*along+across*width;
            if (!clear_path(tank.pos,p) || enemy_blocks_path(tank,p)) continue;
            const auto lane=plan_tower_shot(p,false,false);
            if (!lane.impact) continue;
            Vec pos=tank.pos;
            double heading=tank.heading;
            double separation=10;
            for (int t=1;t<=14;++t) {
                const Vec d=p-pos;
                const Vec q=drive_position(pos,drive_step(d.unit()*std::min(1.,4*d.length()),
                                                         heading,2.5));
                for (const auto& foe : enemies) {
                    const Vec other=foe.pos+foe.velocity*std::min(t,8);
                    separation=std::min(separation,distance(q,other));
                }
                pos=q;
                if (distance(p,pos)<.1) break;
            }
            if (distance(p,pos)>.2 || separation<1.1) continue;
            const double value=std::min(separation,2.)-.15*std::abs(width-2.2)-
                .25*std::abs(along-2.4);
            if (value>best) { best=value; screen_exit=p; }
        }
        if (best>0) {
            screen_deadline=tick+14;
            return follow();
        }
    }
    return drive;
}

}  // namespace zcy
