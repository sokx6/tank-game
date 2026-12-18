#pragma once

// The normal driver looks seven ticks ahead. A long warning can leave
// the runner inside the blast with no reachable exit by the eighth tick.
// Compare reachable positions at impact before entering that region.
inline Vec Bot::blast_approach(const Tank& runner, Vec drive, Vec goal, bool boost) const {
    if (tick > 110 || runner.shield_hp >= 24 || runner.burst ||
        towers[1-side].locks < 3 || plan_tower_shot(runner.pos,false,true).impact)
        return drive;
    const Artillery* warning = nullptr;
    for (const Artillery& shell : artillery) {
        const double gap = distance(runner.pos,shell.pos);
        if (shell.ticks < 1 || gap > 2.5+.365*shell.ticks) continue;
        if (shell.ticks <= 7 || warning) return drive;
        if (shell.ticks <= 10) warning = &shell;
    }
    if (!warning) return drive;
    const double speed = next_move_speed(runner,boost);
    const Vec tower = towers[1-side].pos;
    // Test the current drive, then steering arcs and short changes of
    // direction. On the next frame re-evaluate with the new traffic.
    const auto step = [&](Vec p, Vec input, double& heading, int i) {
        const double rate = std::max(2.5,speed-.05625*i);
        return drive_position(p,drive_step(input,heading,rate));
    };
    Vec original = runner.pos;
    double yaw = runner.heading;
    for (int i=0; i<warning->ticks; ++i)
        original = step(original,drive,yaw,i);
    if (distance(original,warning->pos) > 2.48) return drive;
    double best = -INF;
    Vec answer = drive;
    for (int n=0; n<=32; ++n) {
        const Vec heading = n == 32 ? drive : Vec{std::cos(n*PI/16),std::sin(n*PI/16)};
        for (int leg : {1, 3, 6, warning->ticks}) {
            Vec p = runner.pos;
            double angle = runner.heading;
            bool blocked = false;
            for (int i=0; i<warning->ticks && !blocked; ++i) {
                const Vec command = i<leg ? heading : (goal-p).unit();
                const Vec next = step(p,command,angle,i);
                for (const auto* group : {&allies,&enemies}) {
                    for (const Tank& other : *group) {
                        if (other.id == runner.id) continue;
                        const Vec start = other.pos + other.velocity*std::min(4,i);
                        const Vec end = other.pos + other.velocity*std::min(4,i+1);
                        if (segment_distance(p-start,next-end) < .76) blocked = true;
                    }
                }
                p = next;
            }
            if (blocked || distance(p,warning->pos) < 2.53) continue;
            const double progress = distance(runner.pos,tower) - distance(p,tower);
            const double value = progress + .7*(distance(runner.pos,goal)-distance(p,goal)) +
                .3*dot(heading,drive) + (plan_tower_shot(p,false,false).impact ? 3. : 0.);
            if (value > best) { best = value; answer = heading; }
        }
    }
    return answer;
}
