#pragma once

#include "../bot.hpp"

namespace zcy {

// A wall and a void can leave a heavy stuck at splash range. Check a
// two-leg turn during reload. The scout at the opening may be hidden in
// grass, so use actual stalled frames rather than requiring an enemy ID.
inline Vec Bot::round_siege_corner(const Tank& tank, Vec drive, bool boost) {
    const Tower& target = towers[1-side];
    const double range = distance(tank.pos,target.pos);
    if (tank.reload <= 1 || target.locks != 3 || range <= 9.46 || range > 11.5 ||
        tank.hp <= 16 || incoming_mortar_targets(tank,6) ||
        target.hp-75*target.locks <= mortar_damage_at(range-9.)) {
        siege_turn_until = -1;
        return drive;
    }
    for (const Shot& shot : shots) {
        const Vec p = shot.pos-tank.pos;
        if (segment_distance(p,p+shot.dir*4.8)<1.8) {
            siege_turn_until = -1;
            return drive;
        }
    }
    const Vec forward = (target.pos-tank.pos).unit();
    const double speed = next_move_speed(tank,boost);
    const auto occupied = [&](Vec p, Vec q, int dt) {
        for (const auto* units : {&allies,&enemies}) {
            for (const auto& u : *units) {
                if (u.id==tank.id) continue;
                const Vec last = u.pos + u.velocity*std::min(3,dt-1);
                const Vec next = u.pos + u.velocity*std::min(3,dt);
                if (segment_distance(p-u.pos,q-u.pos)<.76 ||
                    segment_distance(p-last,q-next)<.76) return true;
            }
        }
        return false;
    };
    if (tick<siege_turn_until) {
        const Vec dir = tick<siege_bend_tick ? siege_turn : siege_exit;
        double heading = tank.heading;
        const Vec q = drive_position(tank.pos,drive_step(dir,heading,speed));
        if (distance(q,target.pos)<=11.5 && !occupied(tank.pos,q,1) &&
            distance(q,siege_steps[tick-siege_turn_start])<.3) return dir;
        siege_turn_until = -1;
    }
    if (stalled_ticks[tank.id]<2 || clear_path(tank.pos,tank.pos+forward*1.6) ||
        tank.reload < 6 || tick < siege_turn_start+20) return drive;
    const int horizon = std::min(20,tank.reload-1);
    int best = horizon+1;
    Vec path[20];
    for (int i=0; i<24; ++i) {
        const Vec dir{std::cos(i*PI/12),std::sin(i*PI/12)};
        const Vec across{-dir.y,dir.x};
        for (int leg : {20,2,4,5,6,8}) {
            if (leg<20 && leg>=best) continue;
            const Vec turn = dot(across,forward)>0 ? across : across*-1.;
            Vec p=tank.pos;
            double heading=tank.heading;
            for (int dt=1; dt<best; ++dt) {
                const Vec delta = drive_step(dt<=leg ? dir : turn,heading,
                                             std::max(2.5,speed-.05625*(dt-1)));
                const Vec q = drive_position(p,delta);
                if (occupied(p,q,dt) || distance(q,target.pos)>11.5) break;
                path[dt-1] = p = q;
                if (distance(p,target.pos)>9.46) continue;
                best=dt;
                siege_turn=dir;
                siege_exit=turn;
                siege_bend_tick=tick+leg;
                std::copy(path,path+dt,siege_steps);
                break;
            }
        }
    }
    if (best>horizon) return drive;
    siege_turn_start=tick;
    siege_turn_until=tick+best;
    return siege_turn;
}

}  // namespace zcy
