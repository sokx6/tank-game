#pragma once

#include "../bot.hpp"

namespace zcy {

inline bool Bot::enemy_blocks_path(const Tank& tank, Vec destination) const {
    Vec leg = destination - tank.pos;
    const double length = leg.length();
    if (length < 0.15) return false;
    Vec direction = leg * (1.0 / length);
    for (const Tank& enemy : enemies) {
        if (distance(tank.pos, enemy.pos) > 3.8) continue;
        const double ahead = dot(enemy.pos - tank.pos, direction);
        const double arrival = clamp(ahead * 10.0 / tank.speed, 0, 5);
        Vec predicted = enemy.pos + enemy.velocity * arrival;
        const double projected = dot(predicted - tank.pos, direction);
        if (projected > 0.1 && projected < length + 0.65 &&
            segment_distance(tank.pos - predicted, destination - predicted) < 1.05)
            return true;
    }
    return false;
}

inline bool Bot::clear_wall_contact(const Tank& tank, Vec& goal) const {
    Vec outward;
    double nearest = 0.65;
    for (const Rect& wall : obstacles) {
        const Vec closest{clamp(tank.pos.x, wall.x, wall.x + wall.w),
                          clamp(tank.pos.y, wall.y, wall.y + wall.h)};
        const Vec offset = tank.pos - closest;
        const double gap = offset.length();
        if (gap > 0 && gap < nearest) {
            nearest = gap;
            outward = offset * (1.0 / gap);
        }
    }
    if (outward.length() == 0) return false;
    const Vec lateral{-outward.y, outward.x};
    for (Vec direction : {outward, (outward + lateral).unit(), (outward - lateral).unit()}) {
        const Vec point = tank.pos + direction * 0.9;
        if (free_point(point, 0.48) && clear_path(tank.pos, point) &&
            !enemy_blocks_path(tank, point)) {
            goal = point;
            return true;
        }
    }
    return false;
}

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
    if (tower.hp - tower.locks * 75.0 <= 10.0 && tower_shot.impact &&
        scout.reload <= 1 && tower.shield <= tower_shot.impact) return {};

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

inline ScoutCover Bot::cut_runner(const Tank& scout) {
    if ((towers[1-side].locks == 0 && plan_tower_shot(scout.pos, false, true).impact) ||
        (scout.hp <= 24 && !scout.skill_ready && !scout.shielded)) return {};
    for (const Tank& enemy : enemies) {
        if (enemy.role != "assault" || enemy.shielded) continue;
        const double gap = distance(scout.pos, enemy.pos);
        const Vec home = towers[side].pos - enemy.pos;
        if (home.length() > 21 || gap > 11.5) continue;
        if (gap > 4 && home.length() > 15 &&
            dot(enemy.velocity, home.unit()) < .04 && enemy.id != tracked_sieger) continue;
        const double arrival = std::max(0., gap-1.25) * 10.0 / scout.speed;
        Vec point = enemy.pos + enemy.velocity * std::min(arrival, 7.0);
        if (!clear_path(enemy.pos, point)) point = enemy.pos;
        Vec goal;
        if (!cut_off_assault(scout, enemy, point, goal)) continue;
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

inline Defense Bot::plan_defense() {
    Defense choice;
    if (!ZCY_TEAM_STRATEGY || enemies.empty()) return choice;
    const double home_time = estimated_time(side);
    if (home_time >= estimated_time(1 - side)) return choice;
    double best_saved_damage = 0;
    Defense assault_fallback;
    double best_assault_saved_damage = 0;
    for (const Tank& ally : allies) {
        const bool heavy = ally.role == "heavy";
        // Pulling a tank off a working firing lane cancels its next tower hit.
        if (plan_tower_shot(ally.pos, heavy, true).impact) continue;
        // Do not turn a loaded mortar away from a reachable first volley.
        if (heavy && towers[1 - side].locks == 3 && ally.hp > 32 &&
            distance(ally.pos, towers[1 - side].pos) < 18.0 && home_time > 5.0) continue;
        double siege_time = nearby_tower_hit(ally);
        for (const Tank& enemy : enemies) {
            Interception& trial = interceptions[{ally.id, enemy.id}];
            if (tick < trial.retry_after || enemy.shielded) continue;
            if (tick - trial.assigned <= 2) {
                if (enemy.hp < trial.lowest_hp - 0.5) {
                    trial.lowest_hp = enemy.hp;
                    trial.damaged = tick;
                }
                // A moving attacker can dodge repeatedly from the same firing station.
                if (tick - trial.damaged >= (heavy ? 48 : 31)) {
                    trial.retry_after = tick + (heavy ? 52 : 45);
                    continue;
                }
            }
            const Vec home = towers[side].pos;
            const double tower_gap = distance(enemy.pos, home);
            const bool mortar = enemy.role == "heavy";
            if (tower_gap > (mortar ? 11.5 : 13.85)) continue;
            if (!mortar && !clear_shot(enemy.pos, home - (home - enemy.pos).unit() * 1.35)) continue;
            const double gap = distance(ally.pos, enemy.pos);
            if (!heavy && !clear_shot(ally.pos, enemy.pos)) continue;
            double approach = std::max(0.0, gap - (heavy ? 9.0 : 12.5)) / ally.speed;
            if (approach > 2.0) continue;
            double shot_damage = heavy ? 28.0 : ally.role == "assault" ? 24.0 : 16.0;
            const bool urgent_assault_intercept = enemy.hp <= shot_damage || gap <= 2.6 || tower_gap <= 4.5;
            // Keep routine tower defense with the scout or heavy so the assault can reach its siege lane.
            if (ally.role == "assault" && !urgent_assault_intercept) continue;
            int shots_needed = int(std::ceil(enemy.hp / shot_damage));
            double flight = heavy ? 1.0 : std::min(gap, 12.5) / 12.0;
            Vec bearing = enemy.pos - ally.pos;
            double turn = std::abs(angle_difference(std::atan2(bearing.y, bearing.x), ally.turret));
            double kill_time = std::max({approach, ally.reload / 10.0, turn / (2 * PI)}) + flight +
                (shots_needed - 1) * (heavy ? 3.5 : 1.5);
            if (kill_time >= std::min(8.0, home_time)) continue;
            double dps = mortar ? 9.0 : enemy.role == "assault" ? 10.7 : 6.7;
            Vec to_home = home - enemy.pos;
            double aim_error = std::abs(angle_difference(std::atan2(to_home.y, to_home.x), enemy.turret));
            double threat = aim_error < PI / 5 ? 1.0 : 0.55;
            double prevented = std::min(8.0, home_time - kill_time) * dps * threat;
            double own_dps = heavy ? 9.0 : ally.role == "assault" ? 10.7 : 6.7;
            double lost = std::max(0.0, kill_time + approach - siege_time) * own_dps;
            double saved = (prevented - lost) / (1.0 + kill_time);
            if (ally.role == "assault") {
                if (saved > best_assault_saved_damage) {
                    best_assault_saved_damage = saved;
                    assault_fallback = {ally.id, &enemy};
                }
            } else if (saved > best_saved_damage) {
                best_saved_damage = saved;
                choice = {ally.id, &enemy};
            }
        }
    }
    if (!choice.target) choice = assault_fallback;
    if (choice.target) {
        Interception& trial = interceptions[{choice.defender_id, choice.target->id}];
        if (tick - trial.assigned > 2) {
            trial.damaged = tick;
            trial.lowest_hp = choice.target->hp;
        }
        trial.assigned = tick;
    }
    return choice;
}

}  // namespace zcy
