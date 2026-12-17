#pragma once

#include "../bot.hpp"

namespace zcy {

// When the scout and heavy approach on the same narrow crossing, move
// towards the free edge before either hull has blocked the other. Keep
// firing independently and stop the manoeuvre when the line is obstructed.
inline Vec Bot::pass_opening_screen(const Tank& heavy, Vec drive, bool boost) {
    const Tower& tower=towers[1-side];
    const double sign=tower.pos.x>heavy.pos.x ? 1. : -1.;
    const double range=distance(heavy.pos,tower.pos);
    if (tick<35 || tick>115 || tower.locks!=3 || range<13.5 ||
        heavy.hp<=32 || incoming_mortar_targets(heavy,5)) {
        heavy_screen_until=-1;
        return drive;
    }
    for (const Shot& shot : shots) {
        const Vec p=shot.pos-heavy.pos;
        if (segment_distance(p,p+shot.dir*2.4)<.8) return drive;
    }
    // The manoeuvre is useful before two advancing hulls close a narrow
    // passage. Keep the original combat policy in open lanes.
    const auto open_segment = [&](Vec a, Vec b) { return clear_path(a,b); };
    if (open_segment(heavy.pos,heavy.pos+Vec{0,1.8}) &&
        open_segment(heavy.pos,heavy.pos-Vec{0,1.8})) {
        heavy_screen_until=-1;
        return drive;
    }
    const Tank* marker=nullptr;
    for (const auto& foe : enemies) {
        const Vec rel=foe.pos-heavy.pos;
        if (foe.role=="scout" && rel.x*sign>0 && rel.x*sign<4.5 &&
            std::abs(rel.y)<1.8 && distance(foe.pos,heavy.pos)<5. &&
            foe.velocity.x*sign<-.08 && clear_shot(foe.pos,heavy.pos)) marker=&foe;
    }
    // Yield immediately when the main movement logic needs to pull back.
    // The free-side pass must never hold a vehicle on an unsafe trajectory.
    if (dot(drive,Vec{sign,0})<-.1) {
        heavy_screen_until=-1;
        return drive;
    }
    if (tick>=heavy_screen_until) {
        if (!marker || dot(drive,Vec{sign,0})<0.) return drive;
        // A second visible oncoming hull on the same strip makes waiting
        // for the scout to arrive especially costly. Do not redirect the
        // ordinary single-marker engagement.
        bool approaching_pair=false;
        for (const auto& foe : enemies) {
            if (foe.role!="heavy") continue;
            const Vec rel=foe.pos-heavy.pos;
            if (rel.x*sign>-1. && rel.x*sign<5.5 &&
                std::abs(rel.y)<2.4 && (foe.pos.y-marker->pos.y)*(heavy.pos.y-marker->pos.y)>.2 &&
                distance(foe.pos,marker->pos)<2.5 &&
                foe.velocity.x*sign<-.08)
                approaching_pair=true;
        }
        if (!approaching_pair) return drive;
        const double side=marker->pos.y<heavy.pos.y ? 1. : -1.;
        double best=-INF;
        for (double shift : {.7,1.0,1.3,1.6}) {
            const double lane=heavy.pos.y+side*shift;
            Vec p=heavy.pos;
            double h=heavy.heading, progress=0.;
            for (int i=0;i<14;++i) {
                const double dy=lane-p.y;
                const Vec input=Vec{sign*std::max(.35,std::abs(dy)),dy}.unit();
                const Vec q=drive_position(p,drive_step(input,h,2.5));
                if ((q.x-p.x)*sign<.02) break;
                p=q;
                progress=(p.x-heavy.pos.x)*sign;
            }
            const Vec future=marker->pos+marker->velocity*7.;
            if (progress<2. || distance(p,future)<1.3) continue;
            const double value=progress-.8*std::abs(shift-.9)+.2*distance(p,future);
            if (value>best) { best=value; heavy_screen_lane=lane; }
        }
        if (best==-INF) return drive;
        heavy_screen_until=tick+16;
    }
    const double dy=heavy_screen_lane-heavy.pos.y;
    const Vec cmd=Vec{sign*std::max(.35,std::abs(dy)),dy}.unit();
    double heading=heavy.heading;
    const Vec next=drive_position(heavy.pos,drive_step(cmd,heading,next_move_speed(heavy,boost)));
    if ((next.x-heavy.pos.x)*sign<.01 && std::abs(dy)<.2) {
        heavy_screen_until=-1;
        return drive;
    }
    for (const auto& ally : allies)
        if (ally.id!=heavy.id && segment_distance(heavy.pos-ally.pos,next-ally.pos-ally.velocity)<.76)
            return drive;
    return cmd;
}

}  // namespace zcy
