#pragma once

inline Vec Bot::scout_screen(const Tank& scout, const std::vector<Vec>& assigned) const {
    const Tank* heavy = nullptr;
    for (const Tank& ally : allies) if (ally.role == "heavy") heavy = &ally;
    const bool mortar_threat = heavy && incoming_mortar_targets(*heavy, 8);
    if (!heavy || (heavy->hp >= 100 && !mortar_threat) ||
        (!scout.skill_ready && scout.shield_hp < 24 && scout.carried != "guard" && scout.hp < 96))
        return {};
    if (plan_tower_shot(heavy->pos, true, true).impact && heavy->hp > 64) return {};
    const Tank* shooter = nullptr;
    double worst = 0;
    for (const Tank& enemy : enemies) {
        double risk = tank_incoming_risk(enemy, heavy->pos, 5);
        if (enemy.role == "heavy" && mortar_threat) risk = std::max(risk, 16.0);
        if (risk > worst) { worst = risk; shooter = &enemy; }
    }
    if (!shooter) return {};
    // Reach the threatened ally's firing lane from the side. A scout already
    // elsewhere keeps its own opening; it cannot retroactively stop a shot.
    Vec line = (heavy->pos - shooter->pos).unit();
    Vec across{-line.y, line.x};
    Vec best{};
    double cost = INF;
    for (double ahead : {1.3, 2.4, 3.5}) {
        if (ahead + 0.8 >= distance(heavy->pos, shooter->pos)) continue;
        for (double lateral : {0.0, 0.38, -0.38}) {
            Vec point = heavy->pos - line * ahead + across * lateral;
            double travel = distance(scout.pos, point);
            if (travel > 4 || !clear_path(scout.pos, point)) continue;
            bool occupied = false;
            for (const Tank& ally : allies)
                if (ally.id != scout.id && distance(ally.pos, point) < 0.78) occupied = true;
            if (occupied) continue;
            double value = travel + std::abs(lateral);
            for (Vec goal : assigned) value += std::max(0.0, 1.0 - distance(goal, point));
            if (value < cost) { cost = value; best = point; }
        }
    }
    return best;
}

inline ScoutCover Bot::plan_scout_cover(const Tank& scout) const {
    const Tank* assault = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "assault") assault = &ally;
    if (!assault) return {};

    const Tower& tower = towers[1 - side];
    const TowerShot tower_shot = plan_tower_shot(scout.pos, false, true);
    if (tower_shot.impact && scout.reload <= 1 &&
        tower.shield <= tower_shot.impact) return {};

    ScoutCover best;
    double best_value = -INF;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "heavy") continue;
        const Vec offset = assault->pos - enemy.pos;
        const double gap = offset.length();
        if (gap >= 5.0 || !clear_shot(enemy.pos, assault->pos)) continue;
        const double closing = dot(enemy.velocity - assault->velocity, offset.unit());
        const double aim_error = std::abs(angle_difference(std::atan2(offset.y, offset.x), enemy.turret));
        if (gap > 2.0 && aim_error > PI / 3 && closing < 0.08) continue;
        if (enemy.shielded && tower_shot.impact && tower.shield <= tower_shot.impact) continue;
        const int hostile_cycle = 15;
        const double hostile_damage = enemy.role == "assault" ? 24.0 : 16.0;
        const double survival = std::max(1, enemy.reload) +
            hostile_cycle * std::max(0.0, std::ceil(assault->hp / hostile_damage) - 1.0);

        Vec predicted = enemy.pos + enemy.velocity * 4.0;
        if (!clear_path(enemy.pos, predicted)) predicted = enemy.pos;
        const Vec bearing = (scout.pos - predicted).unit();
        auto consider = [&](Vec point) {
            if (!clear_path(scout.pos, point) || !clear_shot(point, predicted)) return;
            const double travel = distance(point, scout.pos) * 10.0 / scout.speed;
            const double range = distance(point, predicted);
            if (travel > 16.0 || range < 1.35 || range > 8.5) return;
            const Vec attack = (predicted - point).unit();
            const Vec assault_future = assault->pos + assault->velocity * std::min(travel, 5.0);
            const double ally_gap = distance(point, assault_future);
            if (ally_gap < 0.95) return;
            const double aim = std::atan2(attack.y, attack.x);
            const double rotation = std::ceil(std::abs(angle_difference(aim, scout.turret)) / (PI / 5));
            const double hit_time = std::max({1.0, travel, double(scout.reload), rotation}) +
                std::max(0.0, std::ceil((range - 0.92) / 1.2) - 1.0);
            if (hit_time > survival + 3.0 && enemy.hp > 16.0) return;
            const bool masked = segment_distance(point - assault_future, predicted - assault_future) < 0.75;
            const double angle_quality = 1.0 - std::abs(dot(attack, offset.unit()));
            const double value = (5.0 - gap) * 2.2 + (100.0 - assault->hp) / 36.0
                + 2.0 * angle_quality - (masked ? 3.5 : 0.0)
                - 0.26 * hit_time - 0.48 * travel - 0.55 * std::abs(range - 3.5)
                - tank_incoming_risk(enemy, point, int(travel) + 1)
                      * (scout.skill_ready || scout.shielded ? 0.3 : 1.0);
            if (value > best_value) {
                best_value = value;
                best = {&enemy, point};
            }
        };
        consider(scout.pos);
        for (double turn : {0.0, 0.45, -0.45, 0.9, -0.9}) {
            const Vec radial{bearing.x * std::cos(turn) - bearing.y * std::sin(turn),
                             bearing.x * std::sin(turn) + bearing.y * std::cos(turn)};
            for (double range : {3.2, 4.8, 6.4}) consider(predicted + radial * range);
        }
    }
    return best_value >= 0 ? best : ScoutCover{};
}

inline ScoutCover Bot::protect_assault_from_scout(const Tank& scout) {
    const Tank* assault = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "assault") assault = &ally;
    if (!assault || assault->hp <= 0) return {};
    const Tower& tower = towers[1 - side];
    const TowerShot tower_shot = plan_tower_shot(scout.pos, false, true);
    if (tower_shot.impact && scout.reload <= 1 &&
        tower.shield <= tower_shot.impact) return {};

    ScoutCover best;
    double best_cost = INF;
    for (const Tank& enemy : enemies) {
        if (enemy.role != "scout" || enemy.shielded) continue;
        const Vec to_assault = assault->pos - enemy.pos;
        const double danger_gap = to_assault.length();
        if (danger_gap > 4.1 || !clear_shot(enemy.pos, assault->pos)) continue;

        const double aim = std::atan2(to_assault.y, to_assault.x);
        const double aim_error = std::abs(angle_difference(aim, enemy.turret));
        const double incoming = tank_incoming_risk(enemy, assault->pos, 3);
        const double closing = dot(enemy.velocity - assault->velocity, to_assault.unit());
        const bool immediate = danger_gap <= 3.5 &&
            (incoming >= 1.0 || aim_error <= PI / 3.0 || closing > 0.08);
        const bool pressing = danger_gap <= 4.1 && assault->hp <= 64.0 &&
            aim_error <= PI / 6.0 && closing > 0.08;
        if (!immediate && !pressing) continue;

        const double lead = clamp(distance(scout.pos, enemy.pos) * 0.16, 0.0, 2.5);
        Vec predicted = enemy.pos + enemy.velocity * lead;
        if (!clear_path(enemy.pos, predicted)) predicted = enemy.pos;
        const Vec assault_future = assault->pos + assault->velocity * std::min(lead, 2.0);
        const double max_arrival = enemy.reload_known
            ? std::min(10.0, std::max(5.0, enemy.reload + 2.0)) : 8.0;

        auto consider = [&](Vec point) {
            const double range = distance(point, predicted);
            if (range < 1.2 || range > 4.5 || !free_point(point, 0.42) ||
                !clear_path(scout.pos, point) || !clear_shot(point, predicted) ||
                resource_blocks(point, predicted, 0.05) ||
                distance(point, assault_future) < 1.15) return;
            const double travel = distance(scout.pos, point) * 10.0 / scout.speed;
            if (travel > max_arrival) return;
            const double exposure = tank_incoming_risk(enemy, point, int(travel) + 1);
            // Prefer a quick crossfire position near normal scout range while
            // keeping the support vehicle out of the assault hull's path.
            const double cost = travel + 0.35 * std::abs(range - 3.2) +
                0.12 * distance(point, assault_future) +
                exposure * (scout.skill_ready || scout.shielded ? 0.12 : 0.32);
            if (cost < best_cost) {
                best_cost = cost;
                best = {&enemy, point};
            }
        };

        consider(scout.pos);
        const Vec toward = (scout.pos - predicted).unit();
        const Vec across{-toward.y, toward.x};
        for (double radius : {2.0, 3.2, 4.4}) {
            for (double turn : {0.0, 0.7, -0.7, 1.4, -1.4, 2.1, -2.1}) {
                const Vec radial = toward * std::cos(turn) + across * std::sin(turn);
                consider(predicted + radial * radius);
            }
        }
    }
    if (best.target) {
        protected_assault_scout = best.target->id;
        scout_support_return_until = -1;
    } else if (protected_assault_scout >= 0) {
        // Aiming away, losing the firing lane, or losing the close approach
        // ends the escort. Rejoin the tower lane for one short reload window.
        protected_assault_scout = -1;
        scout_support_return_until = tick + 8;
    }
    return best;
}

inline ScoutCover Bot::pressure_close_assault(const Tank& scout) const {
    if (scout.hp <= 24.0 && !scout.shielded && !scout.skill_ready) return {};
    const Tower& target_tower = towers[1 - side];
    const TowerShot tower_shot = plan_tower_shot(scout.pos, false, true);
    if ((target_tower.locks == 0 && tower_shot.impact) ||
        (scout.reload <= 1 && tower_shot.impact &&
         target_tower.shield <= tower_shot.impact)) return {};

    const Tank* ally_assault = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "assault") ally_assault = &ally;
    const Vec home = towers[side].pos;
    ScoutCover best;
    double best_cost = INF;
    for (const Tank& enemy : enemies) {
        if (enemy.role != "assault" || enemy.shielded || enemy.hp <= 0) continue;
        const double home_gap = distance(enemy.pos, home);
        const double gap = distance(scout.pos, enemy.pos);
        if (home_gap > 16.0 || gap > 6.2) continue;
        const Vec toward_home = (home - enemy.pos).unit();
        const double closing = dot(enemy.velocity, toward_home);
        if (home_gap > 13.85 && closing <= 0.06) continue;

        const double eta = std::max(0.0, gap - 2.0) * 10.0 / scout.speed;
        if (eta > 11.0) continue;
        Vec predicted = enemy.pos + enemy.velocity * std::min(4.0, eta);
        if (!clear_path(enemy.pos, predicted)) predicted = enemy.pos;
        const Vec toward_scout = (scout.pos - predicted).unit();
        const Vec across{-toward_scout.y, toward_scout.x};
        const Vec ally_future = ally_assault
            ? ally_assault->pos + ally_assault->velocity * std::min(eta, 4.0)
            : home;

        auto consider = [&](Vec point) {
            const double firing_range = distance(point, predicted);
            const double travel = distance(scout.pos, point) * 10.0 / scout.speed;
            if (firing_range < 1.25 || firing_range > 3.4 || travel > 11.0 ||
                !free_point(point, 0.42) || !clear_path(scout.pos, point) ||
                !clear_shot(point, predicted) || resource_blocks(point, predicted, 0.05) ||
                (ally_assault && distance(point, ally_future) < 1.35)) return;
            const double exposure = tank_incoming_risk(enemy, point, int(travel) + 1);
            const double cost = travel + 0.65 * std::abs(firing_range - 2.2) +
                exposure * (scout.skill_ready || scout.shielded ? 0.12 : 0.32) +
                0.08 * home_gap;
            if (cost < best_cost) {
                best_cost = cost;
                best = {&enemy, point};
            }
        };

        consider(scout.pos);
        for (double radius : {1.6, 2.3, 3.0}) {
            for (double turn : {0.0, 0.7, -0.7, 1.4, -1.4}) {
                const Vec radial = toward_scout * std::cos(turn) + across * std::sin(turn);
                consider(predicted + radial * radius);
            }
        }
    }
    return best;
}

inline bool Bot::cut_off_assault(const Tank& scout, const Tank& enemy, Vec predicted, Vec& waypoint) const {
    const Vec home = (towers[side].pos - predicted).unit();
    const Vec across{-home.y, home.x};
    const Vec intercept = predicted + home * 1.05;
    double best_cost = INF;
    for (double forward : {1.05, 0.0, -1.05}) {
        for (double offset : {0.0, 1.1, -1.1}) {
            const Vec point = predicted + home * forward + across * offset;
            if (distance(point, predicted) < 0.8 || !clear_path(scout.pos, point) ||
                !clear_shot(point, predicted) || resource_blocks(point, predicted, 0.04)) continue;
            const double cost = distance(scout.pos, point) + 0.75 * distance(point, intercept);
            if (cost < best_cost) { best_cost = cost; waypoint = point; }
        }
    }
    if (best_cost < INF) return true;
    // A direct path to the intercept can be blocked. Try one visible
    // corner and require a clear second leg before committing to it.
    for (double span : {1.25, 2.5, 4.0}) {
        for (int i = 0; i < 12; ++i) {
            const double angle = 2 * PI * i / 12;
            const Vec turn = scout.pos + Vec{std::cos(angle), std::sin(angle)} * span;
            if (!clear_path(scout.pos, turn) || !clear_path(turn, enemy.pos)) continue;
            const double cost = span + distance(turn, enemy.pos) + 0.5 * distance(turn, intercept);
            if (cost < best_cost) { best_cost = cost; waypoint = turn; }
        }
    }
    return best_cost < INF;
}

inline bool Bot::recover_contact(const Tank& scout, Vec& entry) {
    if (tick - last_contact > 16 || tick - last_progress > 32 || !last_seen_enemy.count(tracked_sieger)) return false;
    const History& seen = last_seen_enemy.at(tracked_sieger);
    if (seen.tick >= tick || seen.tick < last_contact || distance(scout.pos, seen.pos) > 2.8) return false;
    const Tower& tower = towers[1 - side];
    if (!tower.locks && plan_tower_shot(scout.pos, false, true).impact) return false;
    const Vec ahead = seen.pos + seen.velocity * 2.0;
    double best = INF;
    for (const Rect& patch : grass) {
        auto inside = [&](Vec point, double inset) {
            return Vec{clamp(point.x, patch.x + inset, patch.x + patch.w - inset),
                       clamp(point.y, patch.y + inset, patch.y + patch.h - inset)};
        };
        if (distance(seen.pos, inside(seen.pos, 0.0)) > 0.37) continue;
        const Vec contact = inside(ahead, 0.08);
        if (distance(seen.pos, contact) > 0.75) continue;
        for (int i = 0; i < 16; ++i) {
            const Vec radial{std::cos(i * PI / 8), std::sin(i * PI / 8)};
            const Vec point = inside(contact + radial * 1.15, 0.18);
            if (distance(point, contact) < 0.87 || !clear_path(scout.pos, point) ||
                !clear_shot(point, contact) || enemy_blocks_path(scout, point)) continue;
            const double crossing = segment_distance(scout.pos - contact, point - contact);
            const double cost = distance(scout.pos, point) + 10 * std::max(0.0, 0.79 - crossing);
            if (cost >= best) continue;
            best = cost;
            entry = point;
            grass_contact = contact;
        }
    }
    if (best == INF) return false;
    last_grass_probe = tick;
    return true;
}

inline bool Bot::screen_assault(const Tank& scout, const Tank& runner, Vec& goal) const {
    if (runner.role != "assault" || runner.shielded ||
        (scout.hp <= 24 && !scout.shielded && !scout.skill_ready)) return false;
    const Tower& home = towers[side];
    const double gap = distance(scout.pos, runner.pos);
    if (gap > 7.0 || distance(runner.pos, home.pos) > 17.5) return false;
    const double travel = clamp((gap - 1.0) * 4.0, 1.0, 6.0);
    Vec contact = runner.pos + runner.velocity * travel;
    if (!clear_path(runner.pos, contact)) contact = runner.pos;
    const Vec forward = (home.pos - contact).unit();
    const Vec lateral{-forward.y, forward.x};
    double best = INF;
    for (double depth : {1.05, 1.65, 2.45, 3.2}) {
        for (double shift : {0.0, -0.65, 0.65, -1.05, 1.05}) {
            const Vec point = contact + forward * depth + lateral * shift;
            if (!clear_path(scout.pos, point) || !clear_shot(point, contact)) continue;
            if (segment_distance(scout.pos - runner.pos, point - contact) < 0.75) continue;
            const double cost = distance(scout.pos, point) + 2.5 * std::abs(shift) + 0.45 * depth;
            if (cost < best) { best = cost; goal = point; }
        }
    }
    return best < INF;
}
