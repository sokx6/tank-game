#pragma once

// A wounded runner can disappear one cell beyond a bend. The scout must
// enter the same patch to see it again. Bound the search by the last
// sighting, not by the last step taken toward the patch.
inline bool Bot::follow_grass_exit(const Tank& scout, Vec& waypoint) {
    const Tower& target = towers[1-side];
    const Tower& home = towers[side];
    for (const Tank& runner : enemies) {
        if (runner.role != "assault") continue;
        trail_tick = -100;
        if (runner.hp <= 32 && !runner.shielded && distance(scout.pos,runner.pos) < 4.6 &&
            distance(home.pos,runner.pos) <= 14.5) {
            trail_tick = tick;
            trail_pos = runner.pos;
            trail_velocity = runner.velocity;
        }
        return false;
    }
    const int elapsed = tick - trail_tick;
    if (elapsed < 1 || elapsed > 22 || scout.hp <= 24 || target.locks == 0) return false;
    const TowerShot lane = plan_tower_shot(scout.pos,false,true);
    if (lane.impact && target.hp - 75*target.locks <= 10 && target.shield <= lane.impact)
        return false;
    // The home tower can push the attacker into a patch on the frame
    // it vanishes. Only consider patches touching its last known path.
    Vec expected = trail_pos + trail_velocity;
    if (home.shield >= 30-elapsed && distance(home.pos,expected) <= 9.) {
        const Vec outward = (expected-home.pos).unit();
        for (int n=0; n<25 && clear_path(expected,expected+outward*.2); ++n)
            expected = expected+outward*.2;
    }
    double best = INF;
    for (const Rect& patch : grass) {
        const auto snap = [&](Vec p, double margin) {
            return Vec{clamp(p.x,patch.x+margin,patch.x+patch.w-margin),
                       clamp(p.y,patch.y+margin,patch.y+patch.h-margin)};
        };
        if (std::min(distance(expected,snap(expected,0)),distance(trail_pos,snap(trail_pos,0))) > .39)
            continue;
        if (distance(scout.pos,snap(scout.pos,0)) < .01) {
            trail_tick = -100;
            return false;
        }
        Vec entry = snap(scout.pos,.2);
        if (!free_point(entry) || distance(scout.pos,entry) > 5.2) continue;
        const auto consider = [&](Vec corner) {
            const double cost = distance(scout.pos,corner)+distance(corner,entry);
            if (cost >= best || cost > (25-elapsed)*.25 || !clear_path(scout.pos,corner) ||
                !clear_path(corner,entry) || enemy_blocks_path(scout,corner)) return;
            best = cost;
            waypoint = corner;
        };
        consider(entry);
        if (best <= distance(scout.pos,entry)+.01) continue;
        for (const Rect& wall : obstacles) {
            for (double x : {wall.x-.45,wall.x+wall.w+.45})
                for (double y : {wall.y-.45,wall.y+wall.h+.45})
                    if (distance(scout.pos,{x,y}) > .12) consider({x,y});
        }
    }
    if (best == INF) return false;
    trail_step = tick;
    return true;
}
