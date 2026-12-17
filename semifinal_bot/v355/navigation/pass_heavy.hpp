#pragma once

#include "../bot.hpp"

namespace zcy {

// A stationary heavy in a choke may be repeatedly driving into our hull.
// Score the same steering command against a stopped, creeping or pushing
// opponent. A turn still takes effect when the engine cancels translation.
inline Vec Bot::pass_heavy(const Tank& tank, Vec fallback, bool boost) {
    const Vec to_tower = towers[1-side].pos - tank.pos;
    const bool committed = tick < passing_until;
    if (to_tower.length() <= 11.5 || (!committed && stalled_ticks[tank.id] < 4)) return fallback;
    const Vec forward = to_tower.unit();
    const Tank* blocker = nullptr;
    for (const Tank& other : enemies) {
        const Vec offset = other.pos-tank.pos;
        if (other.role != "heavy" || offset.length() > (committed ? 2.5 : 1.55) ||
            dot(offset,forward) < (committed ? -.3 : .3) || !clear_shot(tank.pos,other.pos)) continue;
        blocker = &other;
        break;
    }
    if (!blocker) return fallback;
    const Vec toward = (blocker->pos-tank.pos).unit();
    Vec push{std::cos(blocker->heading), std::sin(blocker->heading)};
    if (dot(push,toward)>0) push=push*(-1.);
    const double speed = next_move_speed(tank,boost);
    const auto simulate = [&](Vec entry, int duration, double throttle) {
        double heading = tank.heading;
        Vec a=tank.pos, b=blocker->pos;
        double lost=0;
        for (int i=0;i<13;++i) {
            const Vec command = i<duration ? entry : forward;
            const Vec delta = drive_step(command,heading,std::max(2.5,speed-.05625*i));
            Vec next = drive_position(a,delta);
            Vec rival = throttle > 0 ? drive_position(b,push*(blocker->speed*.1*throttle)) : b;
            if (segment_distance(a-b,next-rival) < .761) {
                next=a; rival=b;
            }
            for (const auto* group : {&allies,&enemies}) {
                for (const Tank& other : *group) {
                    if (other.id==tank.id || other.id==blocker->id) continue;
                    if (segment_distance(a-other.pos,next-other.pos) < .761) return -INF;
                }
            }
            if (distance(a,next)<.02) lost+=.25;
            a=next; b=rival;
        }
        const double ahead=dot(a-b,forward);
        const double progress=dot(a-tank.pos,forward);
        return 3*progress + 2*clamp(ahead,-1.,1.) + (ahead>.3 ? 5. : 0.) - lost;
    };
    Vec choice=fallback;
    double best=-INF;
    for (int i=0;i<24;++i) {
        Vec option{std::cos(i*PI/12),std::sin(i*PI/12)};
        for (int duration : {4,7,10}) {
            const double stopped=simulate(option,duration,0.);
            const double creeping=simulate(option,duration,.5);
            const double pushing=simulate(option,duration,1.);
            double score=std::min({stopped,creeping,pushing})+.1*(stopped+creeping+pushing);
            if (committed) score+=dot(option,passing_axis);
            if (score>best) { best=score; choice=option; }
        }
    }
    if (best<=-INF) return fallback;
    if (!committed) passing_until=tick+14;
    passing_axis=choice;
    return choice;
}

}  // namespace zcy
