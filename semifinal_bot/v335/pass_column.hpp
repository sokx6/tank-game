#pragma once

// On a narrow crossing a second oncoming hull removes the time to
// steer after the first pass. Line up before the vehicles meet.
inline Vec Bot::pass_column(const Tank& tank, Vec drive, bool boost) {
    const Tower& goal = towers[1-side];
    const auto cancel = [&]() { pair_pass.until = -1; return drive; };
    if (tick < 28 || tick > 116 || tank.hp <= 24 || goal.locks != 3 ||
        assault_started_siege || plan_tower_shot(tank.pos,false,true).impact ||
        incoming_mortar_targets(tank,5)) return cancel();
    const double sign = goal.pos.x > tank.pos.x ? 1. : -1.;
    const auto steer = [&](Vec p, double y) {
        return Vec{sign*std::max(.35,std::abs(y-p.y)),y-p.y}.unit();
    };
    if (tick >= pair_pass.until) {
        const Tank *marker = nullptr, *runner = nullptr;
        for (const auto& unit : enemies) {
            const Vec d = unit.pos-tank.pos;
            if (d.x*sign < 3. || d.x*sign > 8.2 || std::abs(d.y)>1.6 ||
                !clear_shot(tank.pos,unit.pos)) continue;
            if (unit.role=="scout" && unit.velocity.x*sign<-.08) marker = &unit;
            if (unit.role=="assault") runner = &unit;
        }
        if (!runner || !marker || distance(runner->pos,marker->pos)>3.6 ||
            tank.velocity.x*sign<.08) return drive;

        // Find the two edges where the passing vehicles would meet.
        const double mid = (tank.pos.x+marker->pos.x)*.5;
        double lo = -INF, hi = INF;
        for (const Rect& w : obstacles) {
            if (mid<w.x || mid>w.x+w.w) continue;
            if (w.y+w.h<=tank.pos.y) lo=std::max(lo,w.y+w.h);
            if (w.y>=tank.pos.y) hi=std::min(hi,w.y);
        }
        if (hi-lo < 2.6 || hi-lo > 3.8) return drive;
        const double length = std::min(6.,(marker->pos.x-tank.pos.x)*sign*.5+2.);
        double best = -INF;
        for (double y : {lo+.43,hi-.43}) {
            const Vec end{tank.pos.x+sign*length,y};
            if (!clear_path(tank.pos,end) || !clear_path({mid,y},end)) continue;
            double yaw = tank.heading;
            Vec p = tank.pos;
            double room = 1.6;
            for (int step=1; step<=19; ++step) {
                const Vec next=drive_position(p,drive_step(steer(p,y),yaw,
                    std::max(2.5,next_move_speed(tank,boost)-.05625*(step-1))));
                for (const auto* unit : {marker,runner}) {
                    const auto at = [&](int dt) {
                        return unit->pos+Vec{unit->velocity.x*dt,unit->velocity.y*std::min(dt,3)};
                    };
                    room=std::min(room,segment_distance(p-at(step-1),next-at(step)));
                }
                p=next;
            }
            if (room<.77 || (p.x-tank.pos.x)*sign<3.5) continue;
            const double score = 2.*room-distance(end,goal.pos)-.25*std::abs(y-tank.pos.y);
            if (score > best) { best=score; pair_pass.exit=end; }
        }
        if (best == -INF) return drive;
        pair_pass.until=tick+int(length*4)+5;
        pair_pass.last_move=tick;
    }
    if ((pair_pass.exit.x-tank.pos.x)*sign<.12 || tick-pair_pass.last_move>3 ||
        stalled_ticks[tank.id]>=3) return cancel();
    const Vec command=steer(tank.pos,pair_pass.exit.y);
    double yaw=tank.heading;
    const Vec q=drive_position(tank.pos,drive_step(command,yaw,next_move_speed(tank,boost)));
    for (const Shot& shot : shots)
        if (segment_distance(shot.pos-q,shot.pos+shot.dir*1.2-q)<.5) return drive;
    for (const auto* group : {&allies,&enemies})
        for (const Tank& other : *group)
            if (other.id!=tank.id &&
                segment_distance(tank.pos-other.pos,q-other.pos-other.velocity)<.76) return drive;
    pair_pass.last_move=tick;
    return command;
}
