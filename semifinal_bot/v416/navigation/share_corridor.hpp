#pragma once

#include "../bot.hpp"

namespace zcy {

// A slow mortar and our own heavy can reach a central choke together.
// Choose the passing side before the ordinary collision avoidance starts
// backing out, and check the turn all the way to the first tower shot.
inline Vec Bot::approach_past_mortar(const Tank& heavy, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    const double gap = distance(tower.pos,heavy.pos);
    if (tick<35 || tick>115 || heavy.hp<=48 || tower.hp<300 || !covers.empty() ||
        gap<=11.5 || gap>17.4 || std::abs(heavy.pos.y-tower.pos.y)>2. ||
        incoming_mortar_targets(heavy,7)) return drive;
    const double sign = tower.pos.x>heavy.pos.x ? 1. : -1.;
    const bool committed = tick <= mortar_lane_end;
    const Tank* rival = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role != "heavy") {
            if (distance(heavy.pos,foe.pos)<3.25) return drive;
            continue;
        }
        const double ahead = (foe.pos.x-heavy.pos.x)*sign;
        if (ahead>=-.8 && ahead<=6. && std::abs(heavy.pos.y-foe.pos.y)<2. &&
            clear_shot(heavy.pos,foe.pos)) rival=&foe;
    }
    if (!committed && (!rival || rival->velocity.x*sign>-.08 ||
        (rival->pos.x-heavy.pos.x)*sign < 1.4)) return drive;
    // A runner already fighting the other heavy in the choke needs
    // the shell more than a second vehicle trying to squeeze through.
    if (!committed)
        for (const Tank& ally : allies)
            if (ally.role=="assault" && distance(ally.pos,rival->pos)<3.6 &&
                dot(ally.pos-heavy.pos,rival->pos-heavy.pos)>0) return drive;
    const double speed = next_move_speed(heavy,boost);
    const auto steering = [&](Vec p,double y) {
        const double dy=y-p.y;
        return Vec{sign*std::max(.5,std::abs(dy)),dy}.unit();
    };
    // Keep both the observed and straightened paths. Often the other
    // heavy levels its hull after a diagonal entry into the corridor.
    double best = -INF;
    Vec selected;
    double lane = 0.;
    for (int i=-8;i<=8;++i) {
        const double y=tower.pos.y+i*.2;
        Vec p=heavy.pos, q=rival ? rival->pos : Vec{}, straight=q;
        double yaw=heavy.heading, clearance=2.;
        for (int j=0;j<26;++j) {
            const Vec cmd=steering(p,y);
            const Vec next=drive_position(p,drive_step(cmd,yaw,std::max(2.5,speed-.05625*j)));
            bool blocked=false;
            if (rival) {
                const Vec delta=rival->velocity;
                const Vec end=drive_position(q,{delta.x,j<6 ? delta.y : 0.});
                const Vec level=drive_position(straight,{delta.x,0.});
                const double miss=segment_distance(p-q,next-end);
                const double other=segment_distance(p-straight,next-level);
                clearance=std::min(clearance,std::min(miss,other));
                if (miss<.78 || (j<3 && other<.78) ||
                    (j<3 && segment_distance(p-rival->pos,next-rival->pos)<.765)) break;
                q=end;
                straight=level;
            }
            for (const auto* group : {&allies,&enemies})
                for (const Tank& t : *group) {
                    if (t.id==heavy.id || &t==rival) continue;
                    const Vec a=t.pos+t.velocity*std::min(3,j);
                    const Vec b=t.pos+t.velocity*std::min(3,j+1);
                    if (segment_distance(p-a,next-b)<.78) blocked=true;
                }
            for (const Shot& shot : shots) {
                const Vec a=shot.pos+shot.dir*(1.2*j);
                if (j<11 && segment_distance(a-next,a+shot.dir*1.2-next)<.51 &&
                    clear_shot(shot.pos,next)) blocked=true;
            }
            if (blocked) break;
            p=next;
            if (distance(p,tower.pos)>11.42) continue;
            const double score=4.*std::min(1.15,clearance)-j-
                (committed ? 2.*std::abs(mortar_lane_y-y) : 0.);
            if (score>best) {
                best=score;
                selected=steering(heavy.pos,y);
                lane=y;
            }
            break;
        }
    }
    if (best==-INF) return drive;
    if (!committed) mortar_lane_end=tick+26;
    mortar_lane_y=lane;
    reaching_volley=tick;
    return selected;
}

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
