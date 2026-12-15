#pragma once

// When the last shield falls, one more hit can decide the race. A nearby
// scout may absorb every shot while a straight line to the tower is open
// in the terrain. Turn across its path while reloading to see the far rim.
inline Vec Bot::open_final_lane(const Tank& tank, Vec preferred, bool boost) const {
    const Tower& goal = towers[1-side];
    if (goal.locks || goal.shield > 20 || incoming_mortar_targets(tank, 5) ||
        !plan_tower_shot(tank.pos,false,false).impact ||
        plan_tower_shot(tank.pos,false,true).impact) return preferred;
    const Tank* scout = nullptr;
    for (const auto& enemy : enemies)
        if (enemy.role == "scout" && distance(enemy.pos,tank.pos) < 1.85)
            scout = &enemy;
    if (!scout) return preferred;
    for (const auto& shot : shots) {
        const Vec start = shot.pos-tank.pos;
        if (segment_distance(start,start+shot.dir*4.8) < 1.6) return preferred;
    }
    const double speed = next_move_speed(tank,boost);
    const auto score = [&](Vec dir, bool chase) {
        double h = tank.heading, sh = scout->heading;
        Vec p = tank.pos, other = scout->pos;
        double best = -INF;
        for (int i = 1; i <= 9; ++i) {
            const Vec q = drive_position(p,drive_step(dir,h,std::max(2.5,speed-.05625*(i-1))));
            const Vec next = chase ? drive_position(other,drive_step((p-other).unit(),sh,scout->speed)) : other;
            if (segment_distance(p-other,q-next) >= .76) { p = q; other = next; }
            if (i < std::min(tank.reload,7)) continue;
            const Vec forward = (goal.pos-p).unit();
            const Vec side{-forward.y,forward.x};
            for (double reach : {-1.18, 0., 1.18}) {
                const Vec rim = goal.pos + side*reach;
                const Vec bearing = (rim-p).unit();
                const Vec end = rim-bearing*std::sqrt(1.35*1.35-reach*reach);
                if (distance(end,p) > 12.5 || !clear_shot(p,end,.04) || resource_blocks(p,end)) continue;
                const double space = segment_distance(p-other,end-other);
                const double value = 8*std::min(.9,space) - .4*i
                    - .15*distance(p,goal.pos) + (space>.5 ? 8 : 0);
                best = std::max(best,value);
            }
        }
        return best;
    };
    Vec choice = preferred;
    double best = -INF;
    for (int i=-1; i<16; ++i) {
        const Vec dir = i < 0 ? preferred : Vec{std::cos(i*PI/8),std::sin(i*PI/8)};
        const double a = score(dir,true), b = score(dir,false);
        const double value = std::min(a,b) + .4*a + .15*b;
        if (value > best) { best = value; choice = dir; }
    }
    return choice;
}
