#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout shadowing the heavy can take a shot every 15 ticks. While
// still outside tower range compare turns against three different ways
// that scout might block the lane. Require forward progress even when
// the marker stops or follows the heavy instead of travelling straight.
inline Vec Bot::break_screen(const Tank& tank, Vec fallback, bool boost) const {
    const Vec tower = towers[1-side].pos;
    const double gap = distance(tank.pos,tower);
    if (tick < 40 || tick > 165 || towers[1-side].locks < 2 ||
        tank.hp > 84 || gap <= 11.5 || gap > 17.5 ||
        incoming_mortar_targets(tank,4)) return fallback;
    const Tank* marker = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role=="scout" && distance(tank.pos,foe.pos)<3.25 &&
            clear_shot(tank.pos,foe.pos)) marker=&foe;
    }
    if (!marker) return fallback;
    const auto test = [&](Vec approach, int turn, int mode) {
        Vec p=tank.pos, q=marker->pos;
        double h=tank.heading, risk=0;
        double speed=next_move_speed(tank,boost);
        for (int i=1; i<=14; ++i) {
            const Vec command=i<=turn ? approach : (tower-p).unit();
            Vec next=drive_position(p,drive_step(command,h,speed));
            speed=std::max(2.5,speed-.05625);
            Vec shadow=q;
            if (mode==1) shadow=drive_position(q,marker->velocity);
            if (mode==2) shadow=drive_position(q,(p-q).unit()*.25);
            if (segment_distance(p-q,next-shadow)<.761 &&
                distance(next,shadow)<distance(p,q)+.001) {
                next=p;
                shadow=q;
            }
            for (const auto* group : {&allies,&enemies}) {
                for (const auto& t : *group) {
                    if (t.id==tank.id || t.id==marker->id || distance(t.pos,tank.pos)>5.) continue;
                    if (segment_distance(p-t.pos,next-t.pos)<.76) return -100.;
                }
            }
            p=next;
            q=shadow;
            if (clear_shot(q,p) && distance(q,p)<2.15) risk+=.04;
            const double range=distance(p,tower);
            if (range<=11.48) return 6.+gap-range+(14-i)*.25-risk;
        }
        return gap-distance(p,tower)-risk;
    };
    const auto value = [&](Vec approach,int turn) {
        double a=test(approach,turn,0);
        double b=test(approach,turn,1);
        double c=test(approach,turn,2);
        return .6*std::min({a,b,c})+.1*a+.1*b+.2*c;
    };
    double best=std::max(.35,value(fallback,5)+.45);
    Vec answer=fallback;
    for (int j=0; j<16; ++j) {
        const Vec dir{std::cos(PI*j/8),std::sin(PI*j/8)};
        if (dot(dir,(tower-tank.pos).unit())<-.15) continue;
        for (int turn : {5,10}) {
            const double gain=value(dir,turn);
            if (gain>best) { best=gain; answer=dir; }
        }
    }
    return answer;
}

}  // namespace zcy
