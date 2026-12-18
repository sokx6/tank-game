#pragma once

#include "../bot.hpp"

namespace zcy {

// A heavy on one edge of a blind entrance can hide a second car behind
// the grass. Take the free edge before reaching the wall, while there is
// still room to turn. At the corner hand back to regular pursuit evasion.
inline Vec Bot::enter_grass_edge(const Tank& tank, Vec drive, bool boost) const {
    const Tower& target = towers[1-side];
    if (target.locks != 3 || assault_started_siege || tank.hp <= 32 ||
        tank.burst || tick < pair_pass.until || incoming_mortar_targets(tank,6) ||
        plan_tower_shot(tank.pos,false,true).impact) return drive;
    const double sign = target.pos.x > tank.pos.x ? 1. : -1.;
    const Tank* heavy = nullptr;
    for (const Tank& e : enemies) {
        if (e.role=="scout" && distance(e.pos,tank.pos)<6.) return drive;
        if (e.role=="heavy") heavy=&e;
    }
    if (!heavy || tank.velocity.x*sign < .07) return drive;
    const Vec delta=heavy->pos-tank.pos;
    if (delta.x*sign<2.5 || delta.x*sign>6.1 || std::abs(delta.y)>2.5) return drive;

    for (const Rect& patch : grass) {
        const double entry=sign>0 ? patch.x : patch.x+patch.w;
        const double depth=(heavy->pos.x-entry)*sign;
        if (depth<-.4 || depth>patch.w+.4 || patch.h<1.8) continue;
        const double edge=heavy->pos.y>patch.y+patch.h ? patch.y+.43 : patch.y+patch.h-.43;
        if (std::abs(heavy->pos.y-edge)<1.8 || std::abs(heavy->pos.y-edge)>2.7 ||
            std::abs(tank.pos.y-edge)>1.6) continue;
        for (const Rect& wall : obstacles) {
            const double lip=sign>0 ? wall.x : wall.x+wall.w;
            const double gap=(lip-tank.pos.x)*sign;
            if (gap<=0 || gap>2.5 || std::abs(lip+sign*wall.w-entry)>.01 ||
                (std::abs(wall.y+wall.h-patch.y)>.01 &&
                 std::abs(wall.y-patch.y-patch.h)>.01)) continue;
            const Vec corner{lip,edge};
            if (!clear_path(tank.pos,corner) || !clear_path(corner,{entry+sign,edge})) continue;
            const double dy=edge-tank.pos.y;
            const Vec cmd=Vec{sign*std::max(.35,std::abs(dy)),dy}.unit();
            double h=tank.heading;
            const Vec next=drive_position(tank.pos,drive_step(cmd,h,next_move_speed(tank,boost)));
            if ((next.x-tank.pos.x)*sign<.07) continue;
            for (const Shot& shot : shots)
                if (segment_distance(shot.pos-next,shot.pos+shot.dir*1.2-next)<.5) return drive;
            for (const auto* group : {&allies,&enemies})
                for (const Tank& other : *group)
                    if (other.id!=tank.id && segment_distance(tank.pos-other.pos,
                        next-other.pos-other.velocity)<.77) return drive;
            return cmd;
        }
    }
    return drive;
}

}  // namespace zcy
