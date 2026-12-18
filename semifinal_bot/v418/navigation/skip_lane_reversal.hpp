#pragma once

#include "../bot.hpp"

namespace zcy {

// Recorded approaches include evasive manoeuvres against the opponents
// of that game. Skip a recorded reversal at a narrow entrance when the
// whole passage is clear today. Keep the actual dodge if traffic returns.
inline Vec Bot::skip_lane_reversal(const Tank& tank, Vec drive, bool boost) {
    const auto cancel=[&]() { straight_pass.until=-1; return drive; };
    if (!team_lane || tank.hp<=48 || assault_started_siege || towers[1-side].locks!=3 ||
        tick<pair_pass.until || tick>95 || plan_tower_shot(tank.pos,false,true).impact)
        return cancel();
    const double sign=side ? -1. : 1.;
    if (tick>=straight_pass.until) {
        const auto* route=team_lane->points[1];
        const int cursor=lane_cursor[1];
        if (tank.velocity.x*sign<.08 || cursor<3 || cursor>26) return drive;
        for (const auto& upper : obstacles) {
            const double y=upper.y+upper.h+.5;
            const double entry=sign>0 ? upper.x : upper.x+upper.w;
            const double ahead=(entry-tank.pos.x)*sign;
            if (std::abs(y-tank.pos.y)>.28 || ahead>2.25 || ahead<.65) continue;
            for (const auto& lower : obstacles) {
                if (std::abs(lower.y-y-.5)>.01) continue;
                const double other=sign>0 ? lower.x : lower.x+lower.w;
                if (std::abs(entry-other)>.1) continue;
                const double length=std::max(upper.w,lower.w);
                if (length>4. || std::min(upper.w,lower.w)<1.) continue;
                const Vec exit{entry+sign*(length+.4),y};
                if (!clear_path(tank.pos,{entry,y}) || !clear_path({entry,y},exit)) continue;
                double furthest=-INF;
                bool reversed=false;
                for (int j=cursor; j<=std::min(cursor+15,32); ++j) {
                    const double depth=(route[j].x-entry)*sign;
                    if (std::abs(route[j].y-y)>.55) break;
                    furthest=std::max(furthest,depth);
                    if (furthest>0 && depth<furthest-.6) reversed=true;
                    if (reversed && depth>length-.5) {
                        straight_pass={tick+int((ahead+length+.4)*4)+4,exit,tick};
                        break;
                    }
                }
                if (tick<straight_pass.until) break;
            }
            if (tick<straight_pass.until) break;
        }
    }
    if (tick>=straight_pass.until) return drive;
    const Vec d=straight_pass.exit-tank.pos;
    if (d.x*sign<=.05 || tick-straight_pass.last_move>3 || std::abs(d.y)>.4 ||
        stalled_ticks[tank.id]>=3) return cancel();
    for (const auto* group : {&allies,&enemies})
        for (const Tank& other : *group)
            if (other.id!=tank.id && distance(tank.pos,other.pos)<3.5 &&
                segment_distance(tank.pos-other.pos,straight_pass.exit-other.pos)<1.2)
                return cancel();
    if (incoming_mortar_targets(tank,5)) return drive;
    const Vec cmd=Vec{sign*.45,d.y}.unit();
    double h=tank.heading;
    const Vec q=drive_position(tank.pos,drive_step(cmd,h,next_move_speed(tank,boost)));
    if ((q.x-tank.pos.x)*sign<.07) return drive;
    for (const Shot& s : shots)
        if (segment_distance(s.pos-q,s.pos+s.dir*2.4-q)<.68) return drive;
    straight_pass.last_move=tick;
    return cmd;
}

}  // namespace zcy
