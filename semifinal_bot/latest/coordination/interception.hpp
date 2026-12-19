#pragma once

inline ScoutCover Bot::cut_runner(const Tank& scout, bool tower_guard) {
    const Tower& enemy_tower = towers[1-side];
    const TowerShot shot = plan_tower_shot(scout.pos, false, true);
    if ((shot.impact && (enemy_tower.locks == 0 ||
         (enemy_tower.hp - enemy_tower.locks * 75.0 <= 10.0 && scout.reload <= 1 &&
          enemy_tower.shield <= shot.impact))) ||
        (scout.hp <= 24 && !scout.skill_ready && !scout.shielded)) return {};
    for (const Tank& enemy : enemies) {
        if (enemy.role != "assault" || enemy.shielded) continue;
        const double gap = distance(scout.pos, enemy.pos);
        const Vec home = towers[side].pos - enemy.pos;
        if (home.length() > 21 || gap > 11.5) continue;
        if (tower_guard && home.length() > 13.85) continue;
        if (gap > 4 && home.length() > 15 &&
            dot(enemy.velocity, home.unit()) < .04 && enemy.id != tracked_sieger) continue;
        const double arrival = std::max(0., gap-1.25) * 10.0 / scout.speed;
        Vec point = enemy.pos + enemy.velocity * std::min(arrival, 7.0);
        if (!clear_path(enemy.pos, point)) point = enemy.pos;
        Vec goal;
        if (!cut_off_assault(scout, enemy, point, goal)) continue;
        if (tower_guard && distance(scout.pos, goal) * 10.0 /
            std::max(2.5, scout.speed) > 15.0) continue;
        if (tracked_sieger != enemy.id || tick - last_contact > 5 || enemy.hp < tracked_health)
            last_progress = tick;
        if (tick - last_progress > 40 && gap > 3.2) continue;
        tracked_sieger = enemy.id;
        tracked_health = enemy.hp;
        last_contact = tick;
        return {&enemy, goal};
    }
    return {};
}

inline ScoutCover Bot::maintain_mark(const Tank& scout) {
    const Tower& goal = towers[1-side];
    if (!goal.locks && plan_tower_shot(scout.pos, false, true).impact) return {};
    const bool screened = scout.shielded || scout.skill_ready;
    const double race = 10 * std::min(estimated_time(side), estimated_time(1-side));
    ScoutCover best;
    double best_cost = INF;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "scout" || enemy.shielded) continue;
        const bool pinned = enemy.id == tracked_sieger && tick - last_contact <= 5 &&
            tick - last_progress <= 25;
        const double gap = distance(enemy.pos, scout.pos);
        if (gap > (pinned ? 6.0 : 4.8)) continue;
        const double home = distance(enemy.pos, towers[side].pos);
        if (home > 19 && !pinned) continue;
        const bool heavy = enemy.role == "heavy";
        const int hits = int(std::ceil(enemy.hp / 16.0));
        if (hits > 1 && !screened && scout.hp <= 24) continue;
        const double approach = std::max(0.0, gap - 1.7) * 10 / scout.speed;
        const double finish = std::max(approach, double(scout.reload)) + 15 * (hits - 1);
        if (hits > 1 && finish > race && (heavy || home > 13.85)) continue;
        if (pinned && gap > 3.0 && tick - last_progress > 20) continue;
        const Vec future = enemy.pos + enemy.velocity * std::min(5.0, 1.0 + approach);
        const Vec contact = clear_path(enemy.pos, future) ? future : enemy.pos;
        const Vec axis = (scout.pos - contact).unit();
        const Vec lateral{-axis.y, axis.x};
        for (double angle : {0., 0.55, -0.55, 1.1, -1.1, 1.8, -1.8}) {
            const Vec p = contact + (axis * std::cos(angle) + lateral * std::sin(angle)) * 1.16;
            if (!clear_path(scout.pos, p) || !clear_shot(p, contact) ||
                resource_blocks(p, contact, 0.05)) continue;
            const double cost = finish + 3 * distance(scout.pos, p) - (pinned ? 35 : 0)
                - (heavy ? 0 : 14) - (hits <= 2 ? 18 : 0);
            if (cost < best_cost) { best = {&enemy, p}; best_cost = cost; }
        }
    }
    if (best.target) {
        if (tracked_sieger != best.target->id || tick - last_contact > 5 || best.target->hp < tracked_health)
            last_progress = tick;
        tracked_sieger = best.target->id;
        tracked_health = best.target->hp;
        last_contact = tick;
    }
    return best;
}

inline ScoutCover Bot::intercept_sieger(const Tank& scout) {
    const Tower& tower = towers[1 - side];
    const TowerShot shot = plan_tower_shot(scout.pos, false, true);
    if (shot.impact && (tower.locks == 0 ||
        (tower.hp - tower.locks * 75.0 <= 10.0 && scout.reload <= 1 && tower.shield <= shot.impact))) return {};
    ScoutCover best;
    double best_value = 0;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "scout" || enemy.shielded) continue;
        const bool tracking = enemy.id == tracked_sieger && tick - last_contact <= 4;
        const double gap = distance(scout.pos, enemy.pos);
        const bool finisher = enemy.hp <= 16.0 && gap <= 3.8 && (tracking || scout.reload <= 4);
        if (!finisher && scout.hp <= 32 && !scout.shielded && !scout.skill_ready) continue;
        if (!finisher && enemy.id == tracked_sieger && tick - last_progress > 38 && tick - last_progress < 70) continue;
        const Vec to_home = towers[side].pos - enemy.pos;
        const double closing = dot(enemy.velocity, to_home.unit());
        const bool incoming_assault = enemy.role == "assault" && gap <= 12.0 &&
            to_home.length() <= 20.0 && (closing > 0.05 || to_home.length() <= 13.85 || tracking) &&
            (tracking || (tick < 145 && tower.locks >= 2 && !shot.impact));
        if (!finisher && !incoming_assault) {
            if (gap > (tracking ? 8.0 : 6.5) || to_home.length() > (tracking ? 20.0 : 17.5)) continue;
            if (!tracking && (shot.impact || (to_home.length() > 14.0 && dot(enemy.velocity, to_home.unit()) < 0.05))) continue;
        }
        double support = 0;
        for (const Tank& other : enemies) {
            if (other.id == enemy.id || distance(other.pos, enemy.pos) > 5.0) continue;
            if (other.role == "heavy" || clear_shot(other.pos, scout.pos)) support += 1.0;
        }
        const int hits = int(std::ceil(enemy.hp / 16.0));
        // A second full-health target would pull the scout off the tower for another entire phase.
        if (!tracking && !finisher && !incoming_assault && tick - last_contact <= 8 && hits > 2) continue;
        if (!finisher && support && hits > 2 && !scout.shielded && !scout.skill_ready &&
            scout.hp <= (hits - 1) * 24) continue;
        double close_time = std::max(0.0, gap - 1.6) * 10.0 / scout.speed;
        if (incoming_assault) {
            for (int step = 1; step < close_time; ++step) {
                const Vec future = enemy.pos + enemy.velocity * std::min(step, 10);
                if (!clear_path(enemy.pos, future)) break;
                if (distance(scout.pos, future) <= 1.6 + scout.speed * 0.1 * step) {
                    close_time = step;
                    break;
                }
            }
        }
        const double finish = std::max(double(scout.reload), close_time) + (hits - 1) * 15;
        if (finish >= estimated_time(side) * 10.0 && hits > 1) continue;
        // Count the next three direct tower volleys at risk while chasing a heavy.
        const double urgency = incoming_assault ? 3.0 * 16.0 : 0.0;
        const double value = urgency + (enemy.role == "assault" ? 10.7 : 9.0) * std::min(8.0, (1200 - tick - finish) / 10.0)
            - 0.48 * finish - support * 27.0 + (tracking ? 24.0 : 0.0) + (finisher ? 100.0 : 0.0);
        if (value <= best_value) continue;
        Vec predicted = enemy.pos + enemy.velocity * std::min(7.0, close_time + 2.0);
        if (!clear_path(enemy.pos, predicted)) predicted = enemy.pos;
        Vec cutoff;
        if (incoming_assault && gap > 2.1 && cut_off_assault(scout, enemy, predicted, cutoff)) {
            best = {&enemy, cutoff};
            best_value = value;
            continue;
        }
        const Vec bearing = (scout.pos - predicted).unit();
        const Vec lateral{-bearing.y, bearing.x};
        double shortest = INF;
        Vec waypoint;
        for (double turn : {0.0, 0.7, -0.7, 1.4, -1.4, 2.1, -2.1}) {
            const Vec radial = bearing * std::cos(turn) + lateral * std::sin(turn);
            const Vec point = predicted + radial * 1.05;
            if (!clear_path(scout.pos, point) || !clear_shot(point, predicted) ||
                resource_blocks(point, predicted + radial * 0.42, 0.08)) continue;
            double travel = distance(scout.pos, point);
            if (travel < shortest) { shortest = travel; waypoint = point; }
        }
        if (shortest == INF && finisher && clear_shot(scout.pos, enemy.pos)) {
            // Keep aiming through a turn even when a wall prevents driving to the preferred ring.
            shortest = 0;
            waypoint = scout.pos;
        }
        if (shortest == INF) continue;
        best = {&enemy, waypoint};
        best_value = value;
    }
    if (best.target) {
        if (tracked_sieger != best.target->id || tick - last_contact > 4 || best.target->hp < tracked_health)
            last_progress = tick;
        last_contact = tick;
        tracked_health = best.target->hp;
        tracked_sieger = best.target->id;
    }
    return best;
}
