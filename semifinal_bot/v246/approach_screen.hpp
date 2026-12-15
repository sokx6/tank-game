#pragma once

// Before the first volley, go around a closing scout while the two hulls
// still have room to turn. Require an entry against both pursuit and a stop.
inline Vec Bot::approach_screen(const Tank& tank, Vec preferred, bool boost) const {
    const Tower& tower = towers[1-side];
    const double range = distance(tank.pos, tower.pos);
    if (tick > 140 || tower.locks != 3 || tank.hp >= 100 || tank.reload > 12 ||
        range <= 11.5 || range > 14.25 || incoming_mortar_targets(tank,7)) return preferred;
    const Tank* scout = nullptr;
    for (const auto& other : enemies) {
        if (other.role == "scout") scout = &other;
        else if (distance(other.pos, tank.pos) < 3.) return preferred;
    }
    if (!scout || scout->shielded || !clear_shot(tank.pos,scout->pos)) return preferred;
    const Vec forward = (tower.pos - tank.pos).unit();
    const Vec offset = scout->pos - tank.pos;
    if (offset.length() > 4.5 || dot(offset,forward) < .2) return preferred;
    for (const auto& shot : shots) {
        const Vec relative = shot.pos - tank.pos;
        if (segment_distance(relative,relative + shot.dir*4.8) < 1.65) return preferred;
    }
    const double speed = next_move_speed(tank, boost);
    const auto arrival = [&](Vec entry, int turn, bool pursue) {
        double yaw = tank.heading, rival_yaw = scout->heading;
        Vec p = tank.pos, rival = scout->pos;
        for (int i=0; i<17; ++i) {
            const Vec cmd = i<turn ? entry : (tower.pos-p).unit();
            const Vec q = drive_position(p,drive_step(cmd,yaw,std::max(2.5,speed-.05625*i)));
            const Vec other = pursue ? drive_position(rival,drive_step((p-rival).unit(),rival_yaw,
                std::max(2.5, scout->speed-.05625*(i+1)))) : rival;
            if (segment_distance(p-rival,q-other) < .762) return 100;
            for (const auto* group : {&allies,&enemies}) {
                for (const auto& u : *group) {
                    if (u.id == tank.id || u.id == scout->id) continue;
                    if (segment_distance(p-u.pos,q-u.pos) < .76) return 100;
                }
            }
            p = q;
            rival = other;
            if (distance(p,tower.pos) < 11.15) return i+1;
        }
        return 100;
    };
    auto cost = [&](Vec entry, int turn) {
        const int chase = arrival(entry,turn,true);
        if (chase >= 100) return INF;
        const int hold = arrival(entry,turn,false);
        return hold < 100 ? std::max(chase,hold) + .2*(chase+hold) : INF;
    };
    Vec goal = preferred;
    double best = cost(preferred,5);
    if (best < INF) return preferred;
    for (int i=-1; i<20; ++i) {
        const Vec choice = i < 0 ? forward : Vec{std::cos(i*PI/10), std::sin(i*PI/10)};
        for (int turn : {3,6,10}) {
            const double value = cost(choice,turn);
            if (value < best) { best = value; goal = choice; }
        }
    }
    return goal;
}
