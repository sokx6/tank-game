#pragma once

// A runner disappearing at contact is usually ambiguous. Only release the
// scout early when it actually fired, the last observed HP fit one hit and
// even a boosted step could not have crossed grass or left contact vision.
inline void Bot::observe_runner_exit(const Tank& scout) {
    for (const Tank& runner : enemies) {
        if (runner.role != "assault") continue;
        close_finish_tick = -100;
        if (!runner.shielded && runner.hp <= 16 && scout.reload <= 1 &&
            distance(scout.pos,runner.pos) <= 2.1 &&
            clear_shot(scout.pos,runner.pos) && !resource_blocks(scout.pos,runner.pos)) {
            close_finish_tick = tick;
            close_finish_pos = runner.pos;
            finish_home_locks = towers[side].locks;
        }
        return;
    }
    if (close_finish_tick != tick-1 || scout.reload != 15 ||
        towers[side].locks != finish_home_locks ||
        distance(scout.pos,close_finish_pos) > 2.1) return;
    for (const Rect& r : grass) {
        const Vec edge{clamp(close_finish_pos.x,r.x,r.x+r.w),
                       clamp(close_finish_pos.y,r.y,r.y+r.h)};
        if (distance(close_finish_pos,edge) <= .38) return;
    }
    // Check the first volley from the actual hull heading. A direct line
    // on the map may still cost three stationary frames to turn.
    const Tower& tower = towers[1-side];
    if (tower.shield > 24 || distance(scout.pos,tower.pos)>19 ||
        plan_tower_shot(scout.pos,false,true).impact) return;
    const Vec ahead = (tower.pos-scout.pos).unit();
    const Vec across{-ahead.y,ahead.x};
    double best = INF;
    for (double offset : {0.,.29,-.29,.59,-.59,.92,-.92,1.26,-1.26,1.57,-1.57}) {
        const Vec command = ahead*std::cos(offset)+across*std::sin(offset);
        Vec p = scout.pos;
        double heading = scout.heading;
        for (int frame=1; frame<=scout.reload; ++frame) {
            Vec next = drive_position(p,drive_step(command,heading,2.5));
            if (distance(next,p)<.02 && frame>3) break;
            p=next;
            if (frame<4 || !clear_path(scout.pos,p) || enemy_blocks_path(scout,p)) continue;
            const TowerShot shot = plan_tower_shot(p,false,true,scout.reload);
            if (!shot.impact) continue;
            const int hit = scout.reload-1+shot.impact;
            if (hit<tower.shield) continue;
            const double cost=hit+.05*frame+.2*std::abs(offset);
            if (cost < best) {
                best=cost;
                transfer_goal=p;
                transfer_until=tick+frame;
            }
        }
    }
}

inline bool Bot::transfer_to_tower(const Tank& scout, Vec& goal) {
    if (tick>=transfer_until) return false;
    // The scout only borrows otherwise idle reload frames. Never keep a
    // commitment when the lane fills or a new threat calls for evasion.
    bool cancel = scout.reload<=1 || !shots.empty() || incoming_mortar_targets(scout,6) ||
        !clear_path(scout.pos,transfer_goal) || distance(scout.pos,transfer_goal)<.22 ||
        plan_tower_shot(scout.pos,false,true).impact;
    for (const Tank& e : enemies)
        if (e.role=="assault" || distance(e.pos,scout.pos)<4.2 ||
            segment_distance(e.pos-scout.pos,e.pos-transfer_goal)<1.2) cancel=true;
    for (const Tank& a : allies)
        if (a.id!=scout.id && segment_distance(a.pos-scout.pos,a.pos-transfer_goal)<.9)
            cancel=true;
    if (cancel) { transfer_until=-1; return false; }
    goal=transfer_goal;
    transfer_step=tick;
    return true;
}

// One direct shot can start the next shield before our other vehicles
// reload. If a wall clips the firing lane, turn back toward a nearby
// corner instead of spending this reload on a retreating runner.
inline bool Bot::reserve_phase_finish(const Tank& scout, Vec& lane) const {
    const Tower& target = towers[1-side];
    const Tower& home = towers[side];
    const double left = target.hp - target.locks*75.;
    if (target.shield || left <= 0 || left > 10.001 || target.locks > 2 ||
        scout.reload > 10 || distance(scout.pos,target.pos) > 15.5) return false;
    for (const TowerRound& shot : tower_rounds)
        if (shot.arrival > tick && shot.damage >= left) return false;
    // Keep a close interception if it can remove a threat on the next shot.
    if (target.locks && home.shield < 6) {
        for (const Tank& foe : enemies) {
            if (foe.shielded || distance(scout.pos,foe.pos) > 3.4 ||
                distance(home.pos,foe.pos) > 13.85 || !clear_shot(scout.pos,foe.pos)) continue;
            if (foe.hp <= 16 || home.hp <= 32) return false;
        }
    }
    const int ready = std::max(1,scout.reload);
    if (plan_tower_shot(scout.pos,false,true,ready).impact) {
        lane = scout.pos;
        return true;
    }
    double cost = INF;
    if (!nearby_firing_lane(scout,lane,&cost)) return false;
    const int travel = int(std::ceil(distance(scout.pos,lane)*4));
    const auto aim = plan_tower_shot(lane,false,true,std::max(ready,travel));
    return aim.impact && travel <= 12 && std::max(ready,travel)+aim.impact-1 <= ready+14;
}

// Count rounds already due before choosing the unit for a phase finisher.
inline bool Bot::scout_can_end_phase(const Tank& scout, Vec& lane) const {
    const Tower& target = towers[1-side];
    if (tick < 80 || target.locks > 2 || scout.reload > 6) return false;
    const int ready = std::max(1, scout.reload);
    const TowerShot hit = plan_tower_shot(scout.pos, false, true, ready);
    if (!hit.impact) return false;
    const int arrival = ready - 1 + hit.impact;
    if (target.shield > arrival) return false;
    double needed = target.hp - target.locks * 75;
    for (const TowerRound& f : tower_rounds) {
        int due = f.arrival - tick;
        if (due >= std::max(1, target.shield) && due <= arrival) needed -= f.damage;
    }
    if (needed <= 0) return false;
    if (needed > 10.001) return false;
    lane = scout.pos;
    return true;
}

// Cover a missing runner through the next siege window. Avoid following a
// newly respawned assault back to our base while our heavy works alone.
inline bool Bot::scout_replaces_runner(const Tank& scout, const Tank* runner, Vec& lane) {
    const Tower& target = towers[1-side];
    const Tower& home = towers[side];
    if (tick < 125 || scout.hp <= 16 || distance(scout.pos, target.pos) > 19.5) return false;
    if (home.hp > target.hp && tick >= scout_push_until) return false;
    if (runner && (plan_tower_shot(runner->pos, false, true).impact ||
                   distance(runner->pos, target.pos) < 16.5)) return false;
    const TowerShot direct = plan_tower_shot(scout.pos, false, true);
    if (target.shield > 12 || scout.reload > 6) return false;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "scout" || enemy.shielded) continue;
        const double gap = distance(enemy.pos, scout.pos);
        const double reach = distance(enemy.pos, home.pos);
        if (gap < 3.0 && enemy.hp <= 32 && clear_shot(scout.pos, enemy.pos)) return false;
        if (enemy.role == "assault" && reach < 18 && gap < 7.0 &&
            (gap < 3.5 || clear_shot(enemy.pos, home.pos) ||
             (enemy.id == tracked_sieger && tick - last_progress <= 25))) return false;
        if (enemy.role == "heavy" && reach < 11.5 && gap < 4.0 &&
            enemy.hp <= 48 && !home.shield) return false;
    }
    if (direct.impact) {
        // Already on a working lane. Let the normal approach shorten the next
        // flight during reload instead of forcing a full stop.
        return false;
    }
    if (tick < scout_push_until && distance(scout.pos, scout_push_goal) > 0.3 &&
        clear_path(scout.pos, scout_push_goal)) {
        lane = scout_push_goal;
        return true;
    }
    double arrival = INF;
    // Never give up the current interception for a speculative cross-map
    // move. Require a reachable opening within one shield duration.
    if (!nearby_firing_lane(scout, lane, &arrival) || arrival > 30 ||
        distance(scout.pos, lane) < 0.25) return false;
    scout_push_until = tick + 5;
    scout_push_goal = lane;
    return true;
}
