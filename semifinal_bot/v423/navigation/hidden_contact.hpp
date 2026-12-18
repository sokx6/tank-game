#pragma once

#include "../bot.hpp"

namespace zcy {

// A cancelled, terrain-legal step identifies a region occupied by another
// hull. Its direction is not the hidden hull's bearing. Retain independent
// failed steps and the last visible position while our own hull stays put.
inline void Bot::check_hidden_blocker(const Tank& tank) {
    if (tank.role!="assault") return;
    const bool anchored=tick-last_hidden_contact<=3 &&
        distance(tank.pos,hidden_anchor)<.04 && tick-hidden_started<=32;
    if (!anchored) hidden_samples.clear();
    if (grass.empty() || assault_intent.tick!=tick-1 ||
        distance(assault_intent.start,tank.pos)>.02 ||
        distance(assault_intent.start,assault_intent.end)<.12 ||
        !clear_path(assault_intent.start,assault_intent.end)) return;
    for (const auto* group : {&allies,&enemies})
        for (const Tank& other : *group)
            if (other.id!=tank.id && distance(assault_intent.end,other.pos)<1.05) {
                hidden_samples.clear();
                last_hidden_contact=-100;
                return;
            }
    const History* seen=nullptr;
    double closest=INF;
    for (const auto& entry : last_seen_enemy) {
        const auto& h=entry.second;
        const double gap=distance(h.pos,tank.pos);
        if (h.tick<tick && tick-h.tick<=24 && gap<2. && gap<closest) {
            seen=&h;
            closest=gap;
        }
    }
    if (!seen && !anchored && (stalled_ticks[tank.id]<5 ||
        plan_tower_shot(tank.pos,false,true).impact)) return;
    if (!anchored) { hidden_anchor=tank.pos; hidden_started=tick; }
    hidden_samples.push_back({assault_intent.end-tank.pos,tick});
    if (hidden_samples.size()>8) hidden_samples.erase(hidden_samples.begin());
    const Vec prior=seen ? seen->pos+seen->velocity :
        anchored ? hidden_contact : tank.pos+(assault_intent.end-tank.pos).unit()*.85;
    Vec selected;
    double best=INF;
    for (int i=0;i<72;++i) for (double radius : {.765,.81,.855,.90,.945,1.0}) {
        const Vec offset{radius*std::cos(i*PI/36),radius*std::sin(i*PI/36)};
        const Vec p=tank.pos+offset;
        bool concealed=false;
        for (const Rect& r : grass)
            if (p.x>=r.x && p.x<=r.x+r.w && p.y>=r.y && p.y<=r.y+r.h)
                concealed=true;
        if (!concealed || !free_point(p) || !clear_shot(tank.pos,p) ||
            resource_blocks(tank.pos,p) ||
            segment_distance(offset*-1.,assault_intent.end-p)>.77 ||
            (seen && distance(p,seen->pos)>(tick-seen->tick)*.37+.03)) continue;
        double cost=distance(p,prior)*distance(p,prior);
        if (anchored) cost+=2.*distance(p,hidden_contact)*distance(p,hidden_contact);
        for (const auto& sample : hidden_samples) {
            // Older blocked moves constrain the estimate softly because
            // the unseen vehicle may have moved between observations.
            const double error=std::max(0.,segment_distance(offset*-1.,sample.step-offset)-.765);
            cost+=20.*error*error/(1.+.15*(tick-sample.tick));
        }
        if (cost<best) { best=cost; selected=p; }
    }
    if (best==INF) return;
    hidden_contact=selected;
    last_hidden_contact=tick;
}

// Turn and chassis collision are simulated together. A short reverse can
// create room to pass a grass guard, rather than repeating a blocked turn.
// A nominal tower lane can actually end at a hull in the grass.
inline Vec Bot::leave_hidden_contact(const Tank& tank, Vec drive, bool boost) {
    if (grass.empty() || incoming_mortar_targets(tank,5)) return drive;
    const auto lane=plan_tower_shot(tank.pos,false,true);
    const auto safe=[&](Vec p,Vec q,int step) {
        // The inferred centre can be just inside the safety margin.
        // Permit motion away from it, never a closer approach.
        const double minimum=lane.impact ? std::min(.775,distance(p,hidden_contact)-1e-6) : .775;
        if (segment_distance(p-hidden_contact,q-hidden_contact)<minimum) return false;
        for (const auto* group : {&allies,&enemies})
            for (const Tank& u : *group) {
                if (u.id==tank.id) continue;
                if (segment_distance(p-u.pos-u.velocity*std::min(step,3),
                                     q-u.pos-u.velocity*std::min(step+1,3))<.78) return false;
            }
        for (const Shot& s : shots) {
            const Vec a=s.pos+s.dir*(1.2*step)-q;
            if (segment_distance(a,a+s.dir*1.2)<.5) return false;
        }
        return true;
    };
    const double speed=next_move_speed(tank,boost);
    const int elapsed=tick-hidden_escape.tick;
    if (elapsed>=0 && elapsed<int(hidden_escape.steps.size()) &&
        tick-last_hidden_contact<=elapsed+2) {
        if (lane.impact && !passing_concealed_screen) return drive;
        const auto& step=hidden_escape.steps[elapsed];
        double h=tank.heading;
        const Vec q=drive_position(tank.pos,drive_step(step.command,h,speed));
        if (distance(tank.pos,step.start)<.05 && safe(tank.pos,q,0)) return step.command;
        hidden_escape.tick=-100;
    }
    if (tick-last_hidden_contact>2 || stalled_ticks[tank.id]<3 ||
        distance(tank.pos,hidden_contact)>1.1) return drive;
    if (lane.impact) {
        // Only override an apparent firing lane after repeated cancelled
        // legal steps, with the estimated hull directly across our shot.
        if (tank.reload<5 || hidden_samples.size()<2 ||
            tick-guard_bypass.tick<int(guard_bypass.steps.size()) ||
            segment_distance(tank.pos-hidden_contact,lane.aim-hidden_contact)>.36)
            return drive;
    }
    const Vec away=(tank.pos-hidden_contact).unit();
    const Vec forward=(towers[1-side].pos-tank.pos).unit();
    double best=-INF;
    GuardBypass selected;
    for (int back : {0,1,2,3}) for (int i=0;i<32;++i) {
        const Vec side_step{std::cos(i*PI/16),std::sin(i*PI/16)};
        Vec p=tank.pos;
        double h=tank.heading;
        GuardBypass route;
        route.tick=tick;
        bool clear=true;
        double clearance=0.;
        for (int j=0;j<int(route.steps.size());++j) {
            Vec command=j<back ? away : side_step;
            if (lane.impact && j>=back+5) {
                // Curve back towards the tower once the shoulder is clear.
                const Vec along=(p-hidden_contact).unit();
                const Vec tangent{-along.y,along.x};
                command=dot(along,forward)>.15 ? forward :
                    tangent*(dot(tangent,forward)>0 ? 1. : -1.);
            }
            const Vec q=drive_position(p,drive_step(command,h,std::max(2.5,speed-.05625*j)));
            if (!safe(p,q,j)) { clear=false; break; }
            route.steps[j]={p,command};
            p=q;
            if (lane.impact && j+1==std::min(int(route.steps.size()),tank.reload)) {
                const auto ready=plan_tower_shot(p,false,true,j+1);
                if (!ready.impact) { clear=false; break; }
                clearance=segment_distance(p-hidden_contact,ready.aim-hidden_contact);
                if (clearance<.64) { clear=false; break; }
            }
        }
        if (!clear || distance(p,tank.pos)<.55 || distance(p,hidden_contact)<1.1) continue;
        const auto shot=plan_tower_shot(p,false,true,12);
        if (lane.impact && !shot.impact) continue;
        const double score=3.*dot(p-tank.pos,forward)+.6*distance(p,tank.pos)+std::min(1.2,clearance)+
            std::min(2.,distance(p,hidden_contact))+(shot.impact ? 8. : 0.);
        if (score>best) { best=score; selected=route; }
    }
    if (best==-INF) return drive;
    hidden_escape=selected;
    passing_concealed_screen=lane.impact>0;
    return selected.steps[0].command;
}

}  // namespace zcy
