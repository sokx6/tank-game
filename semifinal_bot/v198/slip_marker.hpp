#pragma once

// An opposing scout may turn into our hull every tick. A path that looks
// open against a stationary vehicle can then lose both moves indefinitely.
// Roll both headings forward before committing to a side of the screen.
inline Vec Bot::slip_marker(const Tank& tank, Vec drive, bool boost) {
    const bool heavy = tank.role == "heavy";
    if (tick > 165 || tick < 30 || tank.burst || (!heavy && tick < detour_until) ||
        towers[1-side].locks < 2 || plan_tower_shot(tank.pos,heavy,true).impact) return drive;
    const Tank* mark = nullptr;
    for (const Tank& other : enemies)
        if (other.role == "scout" && distance(other.pos,tank.pos) < 2.6 &&
            clear_shot(tank.pos,other.pos)) mark = &other;
    if (!mark) return drive;
    const Vec tower = towers[1-side].pos;
    const Vec forward = (tower-tank.pos).unit();
    const Vec away = (tank.pos-mark->pos).unit();
    const double speed = next_move_speed(tank,boost);
    const bool committed = tick < slip_until[heavy];
    const bool crossing = heavy && dot(away,forward) < .3 &&
        dot(mark->velocity,away) > .1 && tank.velocity.length() > .08;
    // Keep an opening that is still moving. Only override the usual pass
    // after sustained contact and several actual cancelled steps.
    if (!committed && !crossing && (stalled_ticks[tank.id] < (heavy ? 3 : 5) ||
        distance(tank.pos,mark->pos) > 1.16 || mark->velocity.length() > .06)) return drive;

    struct Rollout { double score; int blocked; };
    const auto roll = [&](Vec entry, int turn, bool pursue) {
        double yaw = tank.heading, chase = mark->heading;
        Vec p = tank.pos, q = mark->pos;
        int blocked = 0, stationary = 0;
        for (int j=0; j<12; ++j) {
            const Vec cmd = j<turn ? entry : (tower-p).unit();
            Vec next = drive_position(p,drive_step(cmd,yaw,std::max(2.5,speed-.05625*j)));
            Vec rival = pursue ? drive_position(q,drive_step((p-q).unit(),chase,
                std::max(2.5,mark->speed-.05625*(j+1)))) : q;
            if (segment_distance(p-q,next-rival) < .7601) {
                next = p;
                rival = q;
                ++blocked;
            }
            for (const auto* group : {&allies,&enemies}) {
                for (const Tank& other : *group) {
                    if (other.id == tank.id || other.id == mark->id) continue;
                    if (segment_distance(p-other.pos,next-other.pos) < .76)
                        return Rollout{-100.,12};
                }
            }
            if (distance(p,next) < .03) ++stationary;
            p = next;
            q = rival;
        }
        const double progress = distance(tank.pos,tower) - distance(p,tower);
        const double lead = dot(p-q,forward);
        double score = 3*progress + 1.5*clamp(lead,-1.,1.) + distance(tank.pos,p)
            - .85*blocked - .24*stationary;
        if (lead > .45) score += 3;
        if (distance(p,tower) < 13.9 && plan_tower_shot(p,heavy,true,12).impact) score += 8;
        if (heavy && !clear_shot(q,p)) score += 2;
        return Rollout{score,blocked};
    };
    const Rollout normal = roll(drive,5,true);
    if (!committed && normal.blocked < 3) return drive;
    Vec best = drive;
    double value = normal.score + .2*roll(drive,5,false).score;
    for (int i=-2; i<20; ++i) {
        const Vec entry = i==-2 ? away : i==-1 ? forward :
            Vec{std::cos(i*PI/10),std::sin(i*PI/10)};
        for (int leg : {3,6,10}) {
            const Rollout push = roll(entry,leg,true);
            if (push.blocked > 4) continue;
            const Rollout hold = roll(entry,leg,false);
            if (hold.blocked > 7) continue;
            double score = push.score + .2*hold.score;
            if (committed) score += 1.25*dot(entry,slip_axis[heavy]);
            if (score > value) { best = entry; value = score; }
        }
    }
    if (!committed && distance(best,drive) > .05) {
        slip_axis[heavy] = best;
        slip_until[heavy] = tick+4;
    }
    return best;
}
