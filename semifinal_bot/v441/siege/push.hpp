#pragma once

inline bool Bot::stage_direct_volley(const Tank& tank, Vec& goal) const {
    if (tank.role == "heavy") return false;
    const Tower& tower = towers[1 - side];
    if (tower.locks > 1 || (!tower.locks && !tower.shield) ||
        (tower.shield && tank.reload > tower.shield)) return false;
    const TowerShot current = plan_tower_shot(tank.pos, false, true);
    if (!current.impact || enemy_blocks_path(tank, tank.pos + (tower.pos - tank.pos).unit() * 2.0))
        return false;
    for (const Tank& enemy : enemies)
        if (distance(enemy.pos, tank.pos) < 4.0 && clear_shot(enemy.pos, tank.pos)) return false;

    const Vec outward = (tank.pos - tower.pos).unit();
    const Vec across{-outward.y, outward.x};
    const double gap = distance(tank.pos, tower.pos);
    const bool in_position = gap >= 9.15 && gap <= 13.5;
    if (!in_position && tower.shield <= current.impact + 3) return false;
    const double current_due = tower_hit_time(tank, tank.pos, current, 0);
    double best = INF;
    auto consider = [&](Vec station) {
        if (!clear_path(tank.pos, station) || enemy_blocks_path(tank, station)) return;
        const TowerShot shot = plan_tower_shot(station, false, true);
        if (!shot.impact) return;
        const double travel = distance(tank.pos, station);
        const double travel_ticks = travel * 10 / tank.speed;
        const double first_due = tower_hit_time(tank, station, shot, travel);
        if (first_due > current_due ||
            (travel > 0.1 && travel_ticks + shot.impact + 1 > current_due)) return;
        const int reload = 15;
        const int launch = int(first_due) - shot.impact + 1;
        const double advance = reload * 0.25 + (tank.boost_cooldown <= launch + 1 ? 1.05 : 0);
        const Vec toward = (tower.pos - station).unit();
        int next_impact = shot.impact;
        const double room = std::max(0.0, distance(station, tower.pos) - 2.1);
        for (double fraction : {0.25, 0.5, 0.75, 1.0}) {
            Vec next = station + toward * std::min(room, advance * fraction);
            if (!clear_path(station, next) || enemy_blocks_path(tank, next)) break;
            TowerShot follow = plan_tower_shot(next, false, true);
            if (!follow.impact) break;
            next_impact = std::min(next_impact, follow.impact);
        }
        // Both first shells must land on time. Firing earlier from farther
        // out puts more of the reload inside the shield window.
        const double second_due = first_due + reload + next_impact - shot.impact;
        double cost = first_due + second_due + 0.06 * travel_ticks;
        for (const Tank& enemy : enemies)
            cost += tank_incoming_risk(enemy, station, int(travel_ticks) + 2);
        if (cost < best) { best = cost; goal = station; }
    };
    consider(tank.pos);
    if (tower.shield > current.impact + 5) {
        for (double step : {1.0, 2.0, 3.0, 4.0, 5.2}) {
            consider(tank.pos + outward * step);
            consider(tank.pos + (outward + across * 0.55).unit() * step);
            consider(tank.pos + (outward - across * 0.55).unit() * step);
        }
    }
    return best < INF && (in_position || tower.shield || distance(tank.pos, goal) > 0.25);
}

inline bool Bot::advance_on_tower(const Tank& tank, const std::vector<Vec>& assigned, Vec& goal) const {
    const Tower& tower = towers[1 - side];
    const bool heavy = tank.role == "heavy";
    const TowerShot current = plan_tower_shot(tank.pos, heavy, true);
    if (!current.impact) return false;
    const double gap = distance(tank.pos, tower.pos);
    const double closest = heavy ? (tower.locks ? 9.18 : 4.5) :
        tank.role == "scout" && tower.locks ? 10.4 : 2.25;
    if (gap <= closest + 0.12) {
        if (tank.role == "scout" && tower.locks && gap > 9.05 &&
            !std::any_of(enemies.begin(), enemies.end(), [&](const Tank& enemy) {
                return distance(enemy.pos, tank.pos) < 4.0 && clear_shot(enemy.pos, tank.pos);
            })) {
            goal = tank.pos;
            return true;
        }
        return false;
    }

    // From far away a loaded vehicle can launch earlier for the exact unlock
    // tick. Keep that launch window, then close the gap during its reload.
    if (!tower.locks && tank.reload <= 1 && tower.shield > current.impact) {
        goal = tank.pos;
        return true;
    }
    Vec forward = (tower.pos - tank.pos).unit();
    Vec across{-forward.y, forward.x};
    Vec current_after = tower.locks ? after_tower_pulse(tank.pos) : tank.pos;
    double post_gap = distance(current_after, tower.pos);
    bool keeps_lane = plan_tower_shot(current_after, heavy, false).impact > 0;
    double best_gain = 0.10;
    for (double angle : {0.0, 0.50, -0.50, 0.96, -0.96, 1.27, -1.27}) {
        Vec direction = forward * std::cos(angle) + across * std::sin(angle);
        for (double reach : {4.4, 2.8, 1.6, 0.8}) {
            double travel = std::min(reach, (gap - closest) / std::cos(angle));
            Vec end = tank.pos + direction * travel;
            double end_gap = distance(end, tower.pos);
            double gain = gap - end_gap;
            if (gain <= best_gain || !clear_path(tank.pos, end)) continue;
            Vec mid = tank.pos + direction * (0.5 * travel);
            if (!plan_tower_shot(mid, heavy, true).impact ||
                !plan_tower_shot(end, heavy, true).impact) continue;
            if (tower.locks && end_gap < 9.18) {
                if (end_gap > 8.95) continue;
                Vec after = after_tower_pulse(end);
                if (!plan_tower_shot(after, heavy, false).impact) continue;
                double retained_gain = post_gap - distance(after, tower.pos);
                if (keeps_lane && retained_gain < 0.10) continue;
                if (keeps_lane) gain = std::min(gain, retained_gain);
            }
            for (const auto* group : {&allies, &enemies}) {
                for (const Tank& other : *group) {
                    if (tank.id == other.id) continue;
                    Vec future = other.pos + other.velocity * std::min(5.0, travel * 10 / tank.speed);
                    if (segment_distance(tank.pos - other.pos, end - future) < 0.80) gain -= travel;
                }
            }
            for (Vec point : assigned)
                gain -= std::max(0.0, 1.3 - distance(end, point));
            for (const Tank& enemy : enemies)
                gain -= std::max(0.0, tank_incoming_risk(enemy, end, 5) -
                                       tank_incoming_risk(enemy, tank.pos, 5));
            if (gain > best_gain) { best_gain = gain; goal = end; }
        }
    }
    return best_gain > 0.10;
}
