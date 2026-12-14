#pragma once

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
