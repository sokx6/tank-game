#pragma once

inline Vec Bot::mortar_station(const Tank& tank, Vec point, const std::vector<Vec>& assigned) const {
    const Tower& tower = towers[1-side];
    double gap = distance(point, tower.pos);
    if (gap <= 9.18 || gap > 11.5) return point;
    Vec inward = (tower.pos - point).unit();
    Vec tangent{-inward.y, inward.x};
    Vec best = point;
    double best_cost = INF;
    // Plan a continuous landing position outside the tower pulse; cell centers
    // alone often leave the edge of a full-damage blast a fraction out of reach.
    for (double angle : {0.0, 0.055, -0.055, 0.12, -0.12}) {
        Vec radial = inward * std::cos(angle) + tangent * std::sin(angle);
        Vec candidate = tower.pos - radial * 9.18;
        if (!clear_path(point, candidate)) continue;
        bool crowded = false;
        for (const auto* group : {&allies, &enemies})
            for (const Tank& unit : *group)
                if (unit.id != tank.id && distance(candidate, unit.pos) < 0.78) crowded = true;
        if (crowded) continue;
        double cost = distance(point, candidate);
        for (Vec ally_goal : assigned)
            cost += std::max(0.0, 1.0 - distance(candidate, ally_goal));
        if (cost < best_cost) { best = candidate; best_cost = cost; }
    }
    return best;
}

inline Vec Bot::after_tower_pulse(Vec point) const {
    const Vec offset = point - towers[1 - side].pos;
    const double gap = offset.length();
    if (gap > 9.0) return point;
    const Vec outward = offset.unit();
    double lo = 0, hi = 5.0;
    if (clear_path(point, point + outward * hi)) return point + outward * hi;
    // Solid walls and impassable ground stop the radial displacement.
    for (int i = 0; i < 8; ++i) {
        double mid = (lo + hi) * 0.5;
        if (clear_path(point, point + outward * mid)) lo = mid;
        else hi = mid;
    }
    return point + outward * lo;
}

inline bool Bot::nearby_firing_lane(const Tank& tank, Vec& goal, double* hit_time) const {
    if (tank.role == "scout" && !hit_time) return false;
    const bool heavy = tank.role == "heavy";
    const Tower& tower = towers[1 - side];
    const double gap = distance(tank.pos, tower.pos);
    if (gap > (heavy ? 17.25 : 19.5)) return false;
    const TowerShot current = plan_tower_shot(tank.pos, heavy, true);
    const double current_damage = current.impact && heavy
        ? mortar_damage_at(distance(current.aim, tower.pos)) : 32.0;
    bool contested = std::any_of(enemies.begin(), enemies.end(), [&](const Tank& enemy) {
        return distance(tank.pos, enemy.pos) < 7 && clear_shot(enemy.pos, tank.pos);
    });
    // A heavy at the edge can touch the tower for only 16 damage. Keep
    // searching for a full-damage station before treating that lane as done.
    // A full tower arc can still improve a weak heavy splash.
    if (current.impact && !(policy != MapPolicy::Direct && heavy && current_damage < 31.5) &&
        (heavy || !contested)) return false;
    const Vec forward = (tower.pos - tank.pos).unit();
    const Vec across{-forward.y, forward.x};
    double best = INF;
    auto consider = [&](Vec station, double travel) {
        TowerShot at_station = plan_tower_shot(station, heavy, true);
        if (!at_station.impact || !clear_path(tank.pos, station)) return;
        const double arrival = travel * 10 / tank.speed;
        const double first_hit = tower_hit_time(tank, station, at_station, travel);
        double cost = first_hit + 0.25 * arrival;
        if (heavy) cost += 8.0 * std::max(0.0, distance(station, tower.pos) - 9.5);
        for (const Tank& enemy : enemies) {
            Vec predicted = enemy.pos + enemy.velocity * std::min(arrival, 6.0);
            double before = distance(tank.pos, enemy.pos);
            double after = distance(station, predicted);
            if (travel > 0 && segment_distance(tank.pos - enemy.pos, station - predicted) < 0.82 &&
                dot(enemy.pos - tank.pos, station - tank.pos) > 0 && after <= before + travel * 0.5)
                return;
            if (enemy.role == "heavy" || !clear_shot(predicted, station)) continue;
            // A direct-fire defender tracking us can take several shots while we
            // reload. Keeping it outside contact range leaves room to strafe.
            double exposure = std::max(0.0, 6.0 - after);
            cost += exposure * (tank.hp <= 48 ? 2.6 : 1.8);
            cost += tank_incoming_risk(enemy, station, int(arrival) + 3);
        }
        if (tower.locks && distance(station, tower.pos) <= 9.0 &&
            !plan_tower_shot(after_tower_pulse(station), heavy, false).impact)
            cost += 15.0;
        if (cost < best) {
            best = cost;
            goal = station;
            if (hit_time) *hit_time = cost;
        }
    };
    consider(tank.pos, 0);
    for (double travel : {0.6, 1.25, 2.5, 4.0, 5.75}) {
        for (int i = 0; i < 20; ++i) {
            double angle = i * PI / 10;
            consider(tank.pos + (forward * std::cos(angle) + across * std::sin(angle)) * travel, travel);
        }
    }
    return best < INF;
}

inline bool Bot::volley_position(const Tank& tank, Vec& goal) const {
    const Tower& tower = towers[1 - side];
    const bool heavy = tank.role == "heavy";
    const int role = heavy ? 2 : tank.role == "assault" ? 1 : 0;
    const TowerShot current = plan_tower_shot(tank.pos, heavy, true);
    const int pressure = siege_pursuer(tank) != nullptr;
    if (tower.locks < 0 || tower.locks > 3 || distance(tank.pos, tower.pos) > 20) return false;
    auto value = [&](Vec launch, Vec follow) {
        double travel = distance(tank.pos, launch);
        if (travel > 7 || !clear_path(tank.pos, launch) || enemy_blocks_path(tank, launch))
            return INF;
        TowerShot first = plan_tower_shot(launch, heavy, true);
        if (!first.impact) return INF;
        const double move_ticks = 10.0 * travel / tank.speed;
        double first_due = std::max({1.0, move_ticks, double(tank.reload),
                                     double(tower.shield - first.impact + 1)}) + first.impact - 1;
        const int cycle = heavy ? 35 : 15;
        Vec after = launch;
        double leg = distance(launch, follow);
        if (leg < cycle * tank.speed / 10.0 && clear_path(launch, follow) &&
            !enemy_blocks_path(tank, follow) && plan_tower_shot(follow, heavy, true).impact) after = follow;
        TowerShot next = plan_tower_shot(after, heavy, true);
        double second_due = first_due - first.impact + cycle + next.impact;
        double cost = 0.6 * first_due + 0.4 * second_due + 0.11 * move_ticks;
        if (heavy) cost += (32 - mortar_damage_at(distance(first.aim, tower.pos))) * 0.8;
        if (tower.locks && distance(after, tower.pos) < 9.0 &&
            !plan_tower_shot(after_tower_pulse(after), heavy, true).impact) cost += cycle;
        for (const Tank& enemy : enemies) {
            cost += tank_incoming_risk(enemy, launch, int(move_ticks) + 1);
            if (distance(enemy.pos, launch) < 1.65) cost += cycle;
        }
        return cost;
    };
    double best = current.impact ? value(tank.pos, tank.pos) - 0.5 : INF;
    bool found = false;
    for (const VolleyStation* station : station_book[role][tower.locks]) {
        // After release a direct gun can close during its reload for a shorter second flight.
        Vec posts[] = {station->launch, station->follow};
        for (Vec post : posts) {
            if (distance(post, tank.pos) < 0.22) continue;
            double cost = value(post, station->follow) + (pressure != station->pressure ? 2.0 : 0.0);
            if (cost < best) { best = cost; goal = post; found = true; }
        }
    }
    return found;
}

inline bool Bot::wait_for_mortar_finisher(const Tank& tank, Vec origin, Vec waypoint, Vec direction,
                              const TowerShot& shot) const {
    const Tower& tower = towers[1 - side];
    const double damage_now = mortar_damage_at(distance(shot.aim, tower.pos));
    const double phase_hp = tower.hp - tower.locks * 75.0;
    if (tank.hp <= 32 || damage_now >= std::min(phase_hp, 32.0) || shot.impact == tower.shield)
        return false;
    const Vec route = (waypoint - origin).unit();
    if (dot(direction, route) < 0.65) return false;

    // Compare which launch ends this tower phase first, including friendly rounds already airborne.
    constexpr int max_wait = 12;
    constexpr int horizon = max_wait + 11;
    const int vulnerable = std::max(1, tower.shield);
    std::array<double, horizon + 1> friendly_damage{};
    for (const TowerRound& round : tower_rounds) {
        int arrival = round.arrival - tick;
        if (arrival >= vulnerable && arrival <= horizon) friendly_damage[arrival] += round.damage;
    }
    auto phase_end = [&](int arrival, double damage) {
        double remaining = phase_hp;
        for (int frame = vulnerable; frame <= horizon; ++frame) {
            remaining -= friendly_damage[frame];
            if (frame == arrival) remaining -= damage;
            if (remaining <= 0.001) return frame;
        }
        return horizon + 1;
    };
    const int end_if_fired = phase_end(shot.impact, damage_now);
    const double room = distance(origin, waypoint);
    for (int delay = 1; delay <= max_wait; ++delay) {
        const double travel = std::min(room, tank.speed * delay / 10.0);
        const Vec station = origin + route * travel;
        if (!clear_path(origin, station) || enemy_blocks_path(tank, station)) break;
        if (tower.locks && distance(station, tower.pos) <= 9.0) break;
        const TowerShot later = plan_tower_shot(station, true, false);
        if (later.impact) {
            const double damage = mortar_damage_at(distance(later.aim, tower.pos));
            if (damage > damage_now && phase_end(delay + later.impact, damage) < end_if_fired)
                return true;
        }
        if (travel == room) break;
    }
    return false;
}
