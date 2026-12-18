#pragma once

// A screen can steer us off a narrow crossing even when the route through
// the next patch is open. Follow the demonstrated line into concealment
// only while it is reachable ahead of the scout.
inline Vec Bot::screened_crossing(const Tank& tank, Vec drive, bool boost) const {
    if (!team_lane || tick > 110 || tick < 28 || tick < detour_until ||
        towers[1-side].locks < 3 || tank.burst || tank.hp <= 16 ||
        plan_tower_shot(tank.pos, false, true).impact) return drive;
    const Tank* scout = nullptr;
    for (const auto& other : enemies)
        if (other.role == "scout" && distance(tank.pos,other.pos) < 4.2)
            scout = &other;
    if (!scout) return drive;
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
    if (in_patch(tank.pos) || in_patch(scout->pos)) return drive;
    for (int i = std::min(32,cursor+10); i >= cursor; --i) {
        const Vec goal = line[i];
        const double gap = distance(tank.pos,goal);
        if (gap > 4.6 || gap < 1.2 || distance(tower,goal) > distance(tower,tank.pos)-.75 ||
            !in_patch(goal,.04) || !clear_path(tank.pos,goal)) continue;
        const Vec dir = (goal-tank.pos).unit();
        // The exit must be beyond the screen, not a place to stop in
        // front of it. A complete turn cannot beat a closing vehicle.
        if (dot(goal-scout->pos,dir) < .45 || dot(tank.pos-scout->pos,dir) > 1.25)
            continue;
        if (dot(drive,dir) > .995) break;
        Vec p = tank.pos;
        double yaw = tank.heading;
        const double speed = next_move_speed(tank,boost);
        bool clear = true;
        for (int step=0; step<5 && clear; ++step) {
            const Vec q = drive_position(p,drive_step(dir,yaw,std::max(2.5,speed-.05625*step)));
            if (dot(q-p,dir) < .12) clear = false;
            for (const auto* group : {&allies,&enemies}) {
                for (const auto& other : *group) {
                    if (other.id == tank.id) continue;
                    const Vec start = other.pos + other.velocity*std::min(3,step);
                    const Vec end = other.pos + other.velocity*std::min(3,step+1);
                    if (segment_distance(p-start,q-end) < .76 ||
                        segment_distance(p-other.pos,q-other.pos) < .76) clear = false;
                }
            }
            p=q;
        }
        if (clear) return dir;
    }
    return drive;
}
