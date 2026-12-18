#pragma once

#include "../bot.hpp"

namespace zcy {

// Direct fire through grass looks clear even when a hidden car is taking
// every hit. A legal drive towards the tower that repeatedly fails is
// independent evidence of contact. Leave the corner during the reload.
inline Vec Bot::pass_hidden_guard(const Tank& tank, Vec drive, bool boost) {
    if (grass.empty() || incoming_mortar_targets(tank,5)) return drive;
    const auto safe = [&](Vec p, Vec q, int i) {
        for (const auto* group : {&allies,&enemies})
            for (const auto& u : *group) {
                if (u.id==tank.id) continue;
                if (segment_distance(p-u.pos-u.velocity*std::min(i,3),
                                     q-u.pos-u.velocity*std::min(i+1,3))<.78) return false;
            }
        for (const Shot& s : shots) {
            Vec r=s.pos+s.dir*(1.2*i)-q;
            if (segment_distance(r,r+s.dir*1.2)<.5) return false;
        }
        return true;
    };
    const double speed=next_move_speed(tank,boost);
    const int elapsed=tick-guard_bypass.tick;
    if (elapsed>=0 && elapsed<int(guard_bypass.steps.size())) {
        const auto& step=guard_bypass.steps[elapsed];
        if (distance(tank.pos,step.start)>.05) return drive;
        double h=tank.heading;
        const Vec q=drive_position(tank.pos,drive_step(step.command,h,speed));
        return safe(tank.pos,q,0) ? step.command : drive;
    }
    if (stalled_ticks[tank.id]<3 || assault_intent.tick!=tick-1 ||
        distance(tank.pos,assault_intent.start)>.02 || tank.reload<=1 ||
        !plan_tower_shot(tank.pos,false,true).impact) return drive;
    const Vec axis=(towers[1-side].pos-tank.pos).unit();
    const Vec step=assault_intent.end-tank.pos;
    if (step.length()<.12 || dot(step.unit(),axis)<.88) return drive;
    const Vec block=tank.pos+step.unit()*.85;
    if (!free_point(block) || !clear_shot(tank.pos,block)) return drive;
    for (const auto* group : {&allies,&enemies})
        for (const auto& u : *group)
            if (u.id!=tank.id && distance(u.pos,block)<1.3) return drive;

    // Try the two adjacent edges of the patch. Simulate the actual turn
    // radius and require both a clear pass and an open line back to the
    // tower. No spectator coordinates are used for hidden vehicles.
    double best=-INF;
    for (const Rect& r : grass) {
        if (block.x<r.x || block.x>r.x+r.w || block.y<r.y || block.y>r.y+r.h) continue;
        for (const Vec along : {Vec{1,0},Vec{0,1},Vec{-1,0},Vec{0,-1}}) {
            if (dot(along,axis)<.45) continue;
            const Vec normal{-along.y,along.x};
            const Vec center{r.x+.5*r.w,r.y+.5*r.h};
            const double off=dot(tank.pos-center,normal);
            const double half=.5*(along.x ? r.h : r.w);
            if (std::abs(std::abs(off)-half)>.44) continue;
            for (double margin : {.57,.85,1.1}) for (int back : {1,2}) {
                const double edge=dot(center,normal)+(off>0 ? 1. : -1.)*(half+margin);
                Vec p=tank.pos;
                double h=tank.heading;
                GuardBypass route;
                route.tick=tick;
                bool clear=true;
                for (int i=0; i<int(route.steps.size()); ++i) {
                    const Vec command=i<back ? step.unit()*-1. :
                        (along*.54+normal*(edge-dot(p,normal))).unit();
                    const Vec q=drive_position(p,drive_step(command,h,std::max(2.5,speed-.05625*i)));
                    // A large commanded turn uses a tick without translation.
                    if (segment_distance(p-block,q-block)<.77 ||
                        !safe(p,q,i)) { clear=false; break; }
                    route.steps[i]={p,command};
                    p=q;
                }
                if (!clear || dot(p-block,along)<.65) continue;
                const auto shot=plan_tower_shot(p,false,true,int(route.steps.size()));
                if (!shot.impact || segment_distance(p-block,shot.aim-block)<.55) continue;
                const double score=dot(p-tank.pos,axis)-.2*shot.impact;
                if (score>best) { best=score; guard_bypass=route; }
            }
        }
    }
    return best>-INF ? guard_bypass.steps[0].command : drive;
}

}  // namespace zcy
