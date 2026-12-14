#pragma once

// Keep the demonstrated spacing in the first few seconds. A corner that
// is reachable on foot may be a bad shortcut for a hull still turning.
inline bool Bot::timed_entry(const Tank& tank, Vec& command, bool boost) const {
    if (!team_lane || tick >= 70 || tank.hp < 75 || towers[1-side].locks < 3) return false;
    const int role = tank.role == "scout" ? 0 : tank.role == "assault" ? 1 : 2;
    if (!(entry_mask(field_name,side) & (1<<role)) ||
        plan_tower_shot(tank.pos,role==2,true).impact) return false;
    for (const Tank& foe : enemies)
        if (distance(tank.pos,foe.pos)<3.4) return false;
    const auto* path = team_lane->points[role];
    auto at = [&](int step) {
        const int i = step/3;
        return path[i] + (path[i+1]-path[i]) * ((step%3)/3.);
    };
    if (distance(tank.pos, at(tick)) > 1.45) return false;
    const double stride = next_move_speed(tank,boost)*.1;
    for (int look : {3,2,1,5}) {
        const Vec goal = at(tick+look);
        const Vec delta = goal-tank.pos;
        if (delta.length() < .14 || !clear_path(tank.pos,goal)) continue;
        const Vec drive = delta.unit()*std::min(1.,delta.length()/(look*stride));
        double heading = tank.heading;
        Vec p = tank.pos;
        for (int k=1; k<=4; ++k) {
            const Vec q = drive_position(p,drive_step(drive,heading,stride*10));
            for (const auto* group : {&allies, &enemies})
                for (const Tank& other : *group)
                    if (other.id!=tank.id && segment_distance(
                        p-other.pos-other.velocity*(k-1),q-other.pos-other.velocity*k)<.77)
                        return false;
            for (const auto& shot : shots) {
                const Vec end = shot.pos + shot.dir*(1.2*k);
                if (segment_distance(q-end+shot.dir*1.2,q-end)<.5) return false;
            }
            for (const auto& shell : artillery)
                if (shell.ticks<=k+2 && distance(shell.pos,q)<3.1) return false;
            p=q;
        }
        command=drive;
        return true;
    }
    return false;
}
