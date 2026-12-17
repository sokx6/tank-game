#pragma once

#include "../bot.hpp"

namespace zcy {

// Check the other end of a wall before an incoming scout can pin us at
// the near end. Commit only when both legs of the bypass are traversable.
inline Vec Bot::bypass_intercept(const Tank& tank, Vec drive, bool boost) {
    const Vec tower=towers[1-side].pos;
    if (tick<38 || tick>130 || tank.hp<=32 || towers[1-side].locks<3 ||
        assault_started_siege || plan_tower_shot(tank.pos,false,false).impact ||
        distance(tank.pos,tower)>21 || incoming_mortar_targets(tank,6)) {
        bypass_deadline=-1;
        return drive;
    }
    for (const auto& shot : shots) {
        const Vec offset=shot.pos-tank.pos;
        if (segment_distance(offset,offset+shot.dir*4.8)<1.6) return drive;
    }
    if (tick>=bypass_deadline) {
        if (tick-bypass_attempt<25) return drive;
        const Tank* marker=nullptr;
        for (const auto& e : enemies) {
            const Vec offset=e.pos-tank.pos;
            if (e.role!="scout" || offset.length()<2.6 || offset.length()>5.6 ||
                dot(offset,tower-tank.pos)<=0 || dot(offset.unit(),e.velocity)>-.08 ||
                clear_path(tank.pos,e.pos)) continue;
            marker=&e;
        }
        if (!marker) return drive;
        double best=INF;
        for (const Rect& w : walls) {
            const bool vertical = w.h>w.w;
            if (std::min(w.w,w.h)>2 || std::max(w.w,w.h)>5) continue;
            // Use the long axis as the local Y axis, including horizontal walls.
            auto local=[&](Vec p) { return vertical ? p : Vec{p.y,p.x}; };
            const Vec p=local(tank.pos), q=local(marker->pos);
            const Vec lo=local({w.x,w.y}), hi=local({w.x+w.w,w.y+w.h});
            const double sign=p.x>hi.x ? 1. : -1.;
            const double start=sign>0 ? hi.x : lo.x;
            const double end=sign>0 ? lo.x : hi.x;
            if ((p.x-start)*sign<.35 || (p.x-start)*sign>1.4 || (end-q.x)*sign<.1 ||
                (local(tower).x-end)*sign>0) continue;
            const bool upper=q.y<lo.y;
            if (!upper && q.y<hi.y) continue;
            const double mouth=upper ? lo.y-.5 : hi.y+.5;
            if (std::abs(p.y-mouth)>1.65) continue;
            const double exit=upper ? hi.y+.5 : lo.y-.5;
            const Vec bend=local({start+sign*.5,exit});
            // Leave space behind the wall. A marker on the far side
            // can still hold the corner if we hug its edge on the exit.
            const Vec beyond=local({end-sign*2.5,exit+(upper ? 1.4 : -1.4)});
            if (!clear_path(tank.pos,bend) || !clear_path(bend,beyond) ||
                distance(beyond,tower)>distance(tank.pos,tower)-1. ||
                distance(marker->pos,bend)<distance(tank.pos,bend)+.8) continue;
            const double score=distance(tank.pos,bend)+distance(bend,beyond)+distance(beyond,tower);
            if (score<best) { best=score; bypass_turn=bend; bypass_exit=beyond; }
        }
        if (best==INF) return drive;
        bypass_attempt=tick;
        bypass_deadline=tick+std::min(42,6+int(std::ceil(4*(distance(tank.pos,bypass_turn)+
                                                        distance(bypass_turn,bypass_exit)))));
    }
    if (distance(tank.pos,bypass_turn)<.18 || clear_path(tank.pos,bypass_exit))
        bypass_turn=bypass_exit;
    const Vec delta=bypass_turn-tank.pos;
    if (delta.length()<.18 || !clear_path(tank.pos,bypass_turn)) {
        bypass_deadline=-1;
        return drive;
    }
    for (const auto* group : {&allies,&enemies})
        for (const auto& u : *group)
            if (u.id!=tank.id && segment_distance(tank.pos-u.pos,bypass_turn-u.pos)<.78)
                return drive;
    return delta.unit()*std::min(1.,10*delta.length()/next_move_speed(tank,boost));
}

}  // namespace zcy
