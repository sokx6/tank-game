#pragma once

// An assault can oscillate by a quarter cell forever without registering
// a cancelled step. Measure displacement across several steering updates.
inline Vec Bot::clear_scout(const Tank& tank, Vec preferred, bool boost) {
    auto& memory = runner_contact;
    const auto& tower = towers[1-side];
    if (tick > 180 || tower.locks < 2 || tank.burst || tick < detour_until ||
        plan_tower_shot(tank.pos,false,true).impact) return preferred;
    const Tank* scout = nullptr;
    for (const auto& other : enemies)
        if (other.role == "scout" && distance(tank.pos,other.pos) < 2.25 &&
            clear_shot(tank.pos,other.pos)) scout = &other;
    if (!scout) return preferred;
    const Vec ahead = (tower.pos-tank.pos).unit();
    const double gap = distance(tank.pos,scout->pos);
    if (memory.seen + 1 != tick) memory = {};
    memory.seen = tick;
    if (tick < memory.finish) {
        const Vec course = tick < memory.turn ? memory.entry : memory.exit;
        if (dot(tank.pos-scout->pos,ahead) > .8 || stalled_ticks[tank.id] >= 4)
            memory.finish = -1;
        else return course;
    }
    if (!memory.start || distance(tank.pos,memory.anchor) > .95 || gap > 1.55) {
        memory.anchor = tank.pos;
        memory.start = tick;
        return preferred;
    }
    if (tick - memory.start < 7 || gap > 1.3) return preferred;
    memory.start = tick;
    memory.anchor = tank.pos;
    const double speed = next_move_speed(tank,boost);
    const auto simulate = [&](Vec entry, int turn, Vec exit, int response) {
        Vec p = tank.pos, q = scout->pos;
        double yaw = tank.heading, chase = scout->heading;
        int blocked = 0;
        for (int j=0; j<16; ++j) {
            const Vec dir = j < turn ? entry : exit;
            Vec a = drive_position(p,drive_step(dir,yaw,std::max(2.5,speed-.05625*j)));
            Vec b = q;
            if (response) {
                const Vec toward = p-q + (response == 2 ? ahead*.85 : Vec{});
                b = drive_position(q,drive_step(toward.unit(),chase,
                    std::max(2.5,scout->speed-.05625*(j+1))));
            }
            if (segment_distance(p-q,a-b) < .76) {
                a = p;
                b = q;
                ++blocked;
            }
            for (const auto* group : {&allies,&enemies})
                for (const Tank& other : *group) {
                    if (other.id == tank.id || other.id == scout->id) continue;
                    if (segment_distance(p-other.pos,a-other.pos) < .76) return -50.;
                }
            p = a;
            q = b;
        }
        const double gain = distance(tank.pos,tower.pos)-distance(p,tower.pos);
        const double lead = dot(p-q,ahead);
        double score = 3*gain + distance(tank.pos,p) + 2*clamp(lead,-1.,1.) - .5*blocked;
        if (lead > .4) score += 4;
        if (plan_tower_shot(p,false,true,16).impact) score += 9;
        return score;
    };
    const auto value = [&](Vec entry, int turn, Vec exit) {
        const double hold = simulate(entry,turn,exit,0);
        const double follow = simulate(entry,turn,exit,1);
        const double cut = simulate(entry,turn,exit,2);
        return .4*std::min({hold,follow,cut}) + .2*(hold+follow+cut);
    };
    double best = std::max(1.,value(preferred,8,ahead)+1.);
    for (int i=0; i<20; ++i) {
        const Vec entry{std::cos(i*PI/10),std::sin(i*PI/10)};
        for (int turn : {5,9,12}) {
            for (double angle : {0.,-.78,.78}) {
                const Vec exit = ahead*std::cos(angle) + Vec{-ahead.y,ahead.x}*std::sin(angle);
                double score = value(entry,turn,exit);
                if (score <= best) continue;
                best = score;
                memory.entry = entry;
                memory.exit = exit;
                memory.turn = tick + turn;
                memory.finish = tick + 16;
            }
        }
    }
    return tick < memory.finish ? memory.entry : preferred;
}
