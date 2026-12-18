#pragma once

// A screen can steer us off a narrow crossing even when the route through
// the next patch is open. Follow the demonstrated line into concealment
// only while it is reachable ahead of the scout.
inline Vec Bot::screened_crossing(const Tank& tank, Vec drive, bool boost) {
    if (!team_lane || tick > 110 || tick < 28 || tick < detour_until ||
        towers[1-side].locks < 3 || tank.burst || tank.hp <= 16 ||
        plan_tower_shot(tank.pos, false, true).impact) return drive;
    const Tank* scout = nullptr;
    for (const auto& other : enemies)
        if (other.role == "scout" && distance(tank.pos,other.pos) < 4.2)
            scout = &other;
    if (!scout) return drive;
    // Moving at normal speed on a working approach does not need a
    // correction. Intervene after a stall, then allow time to enter.
    if (tick > crossing_until && !stalled_ticks[tank.id]) return drive;
    const auto* line = team_lane->points[1];
    const Vec tower = towers[1-side].pos;
    const int cursor = lane_cursor[1];
    const auto in_patch = [&](Vec p, double margin=0.) {
        for (const Rect& r : grass)
            if (p.x >= r.x+margin && p.x < r.x+r.w-margin &&
                p.y >= r.y+margin && p.y < r.y+r.h-margin) return true;
        return false;
    };
    // A scout already inside can see us in connected grass. Once inside
    // let the regular driver choose the next exit or respond to contact.
    if (in_patch(tank.pos) || in_patch(scout->pos)) {
        crossing_until = -1;
        return drive;
    }
    for (int i = std::min(32,cursor+10); i >= cursor; --i) {
        const Vec goal = line[i];
        const double gap = distance(tank.pos,goal);
        if (gap > 4.6 || gap < 1.2 || distance(tower,goal) > distance(tower,tank.pos)-.75 ||
            !in_patch(goal,.04)) continue;
        // A straight chord to a hidden point can clip the inside corner
        // of the entrance. Take a short leg along the approach first.
        Vec next = goal;
        if (!clear_path(tank.pos,goal)) {
            int j = i-1;
            for (;j >= cursor; --j) {
                if (distance(tank.pos,line[j]) < .45 ||
                    !clear_path(tank.pos,line[j]) || !clear_path(line[j],goal)) continue;
                next = line[j];
                break;
            }
            if (j < cursor) continue;
        }
        const Vec dir = (next-tank.pos).unit();
        // The exit must be beyond the screen, not a place to stop in
        // front of it. A complete turn cannot beat a closing vehicle.
        if (dot(goal-scout->pos,dir) < .45 || dot(tank.pos-scout->pos,dir) > 1.25)
            continue;
        if (dot(drive,dir) > .995) break;
        Vec p = tank.pos;
        double yaw = tank.heading;
        const double speed = next_move_speed(tank,boost);
        bool clear = true;
        // Reassess moving traffic every tick. Do not extrapolate a scout
        // through the entrance after it could have reached a wall.
        for (int step=0; step<2 && clear; ++step) {
            const Vec q = drive_position(p,drive_step(dir,yaw,std::max(2.5,speed-.05625*step)));
            if (dot(q-p,dir) < .12) clear = false;
            for (const auto* group : {&allies,&enemies}) {
                for (const auto& other : *group) {
                    if (other.id == tank.id) continue;
                    const Vec start = other.pos + other.velocity*step;
                    const Vec end = drive_position(start,other.velocity);
                    if (segment_distance(p-start,q-end) < .76 ||
                        segment_distance(p-other.pos,q-other.pos) < .76) clear = false;
                }
            }
            p=q;
        }
        if (clear) {
            if (crossing_until < tick) crossing_until = tick + int(std::ceil(gap*4));
            return dir;
        }
    }
    return drive;
}
