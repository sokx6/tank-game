#include "bot.hpp"

namespace zcy {

#include "data/siege_openings.hpp"

// Movement resolves before contact on every tick, including the launch tick.
// Test only the part of the ray traversed on that tick, up to the tower rim.
bool Bot::lane_intercepted(Vec start, Vec ray, double length, int release, bool check_screen) const {
    for (const Tank& enemy : enemies) {
        const Vec offset = enemy.pos - start;
        const double along = dot(offset, ray);
        const double across = std::abs(offset.x * ray.y - offset.y * ray.x);
        const double drift = enemy.velocity.length() * 7.0 + 0.46;
        // A close scout can brake across the lane while tracking the shooter.
        // Retain the stationary forecast as well as its current velocity.
        if (check_screen && enemy.role == "scout" && along >= 0 &&
            along <= length && along <= 3.6 && across <= 0.47) return true;
        if (along < -drift || along > length + drift || across > drift) continue;
        for (int step = 0; step * 1.2 < length; ++step) {
            const double begin = step * 1.2;
            const double end = std::min(length, begin + 1.2);
            if (along - drift > end || along + drift < begin) continue;
            const Vec predicted = offset + enemy.velocity * std::min(release + step, 7);
            const double closest = clamp(dot(predicted, ray), begin, end);
            const Vec miss = predicted - ray * closest;
            if (dot(miss, miss) < 0.45 * 0.45) return true;
        }
    }
    return false;
}

TowerShot Bot::plan_tower_shot(Vec origin, bool heavy, bool check_units, int release,
                         bool check_screen) const {
    const Vec center = towers[1 - side].pos;
    const Vec offset = center - origin;
    const double gap = offset.length();
    if (heavy) {
        if (gap < 1.0 || gap > 11.5) return {};
        double range = clamp(gap, 1.0, 9.0);
        Vec aim = origin + offset * (range / gap);
        int impact = 1 + std::max(5, int(std::ceil(range / 0.9)));
        // Keep full tower damage while also catching vehicles beside the tower.
        if (check_units && distance(aim, center) <= 0.5) {
            const Vec center_aim = aim;
            double best_gain = 0;
            for (const Tank& enemy : enemies) {
                Vec future = enemy.pos + enemy.velocity * impact;
                Vec candidate = center + (future - center).unit() * 0.46;
                double reach = distance(origin, candidate);
                if (reach < 1 || reach > 9 || distance(candidate, future) > 2.45) continue;
                double gain = distance(center_aim, future) - distance(candidate, future);
                if (gain > best_gain) {
                    best_gain = gain;
                    aim = candidate;
                    range = reach;
                }
            }
        }
        return {aim, 1 + std::max(5, int(std::ceil(range / 0.9)))};
    }
    constexpr double radius = 1.35, muzzle = 0.5;
    if (gap <= radius || gap > 12.0 + muzzle + radius) return {};
    const Vec forward = offset.unit();
    const Vec lateral{-forward.y, forward.x};
    auto trace = [&](double slope, double margin) -> TowerShot {
        const Vec ray = (forward + lateral * slope).unit();
        const double cross = dot(offset, Vec{-ray.y, ray.x});
        if (std::abs(cross) > radius) return {};
        const double entry = dot(offset, ray) - std::sqrt(radius * radius - cross * cross);
        if (entry - muzzle > 12.0) return {};
        const Vec contact = origin + ray * entry;
        if (!clear_shot(origin, contact, margin) || resource_blocks(origin, contact, 0.02)) return {};
        const Vec start = origin + ray * muzzle;
        if (check_units && lane_intercepted(start, ray, entry - muzzle, release, check_screen)) return {};
        return {center + lateral * (slope * gap), std::max(1, int(std::ceil((entry - muzzle) / 1.2)))};
    };
    TowerShot direct = trace(0, 0.06);
    if (direct.impact) return direct;

    // Work in slopes about the tower axis. Near maximum range only a
    // sub-arc of the tower is reachable before a direct round expires.
    constexpr double reach = 12.0 + muzzle;
    constexpr double usable = radius - 0.01;
    double limit = usable / std::sqrt(gap * gap - usable * usable);
    if (gap * gap > reach * reach + usable * usable) {
        const double cosine = (gap * gap + reach * reach - usable * usable) / (2 * gap * reach);
        if (cosine >= 1.0) return {};
        limit = std::sqrt(1.0 - cosine * cosine) / cosine;
    }
    // Subtract the shadows of walls from the cone. Intervals can split,
    // so retain both sides of a narrow obstacle until the final trace.
    constexpr double margin = 0.012;
    std::vector<std::pair<double, double>> windows{{-limit, limit}};
    for (const Rect& wall : walls) {
        const Vec middle{wall.x + 0.5 * wall.w, wall.y + 0.5 * wall.h};
        const Vec relative = middle - origin;
        const double extent = 0.5 * (wall.w + wall.h) + 2 * margin;
        const double depth = dot(relative, forward);
        if (depth + extent <= 0 || depth - extent >= gap ||
            std::abs(dot(relative, lateral)) > extent + radius) continue;
        double lo = INF, hi = -INF;
        for (double x : {wall.x - margin, wall.x + wall.w + margin}) {
            for (double y : {wall.y - margin, wall.y + wall.h + margin}) {
                const Vec corner = Vec{x, y} - origin;
                const double slope = dot(corner, lateral) / std::max(1e-6, dot(corner, forward));
                lo = std::min(lo, slope);
                hi = std::max(hi, slope);
            }
        }
        if (hi <= -limit || lo >= limit) continue;
        for (size_t i = windows.size(); i-- > 0;) {
            const auto [left, right] = windows[i];
            if (hi <= left || lo >= right) continue;
            windows.erase(windows.begin() + i);
            if (left < lo) windows.emplace_back(left, lo);
            if (hi < right) windows.emplace_back(hi, right);
        }
        if (windows.empty()) return {};
    }
    std::sort(windows.begin(), windows.end(), [](const auto& a, const auto& b) {
        return a.second - a.first > b.second - b.first;
    });
    for (const auto& [left, right] : windows) {
        for (double fraction : {0.5, 0.22, 0.78, 0.06, 0.94}) {
            TowerShot shot = trace(left + (right - left) * fraction, margin);
            if (shot.impact) return shot;
        }
    }
    return {};
}

double Bot::estimated_time(int owner) const {
    double rate = damage_rate[owner];
    for (const Tank& tank : owner == side ? enemies : allies) {
        double d = distance(tank.pos, towers[owner].pos);
        double reach = tank.role == "heavy" ? 9.0 : 12.0;
        if (d > reach + 2 || (tank.role != "heavy" && !clear_shot(tank.pos, towers[owner].pos))) continue;
        double firing = tank.role == "heavy" ? 8.0 : tank.role == "assault" ? 10.7 : 6.7;
        rate += firing * (d <= reach ? 0.65 : 0.25);
    }
    if (rate < 0.2) return INF;
    return towers[owner].hp / rate + towers[owner].locks * 3.0 + towers[owner].shield / 10.0;
}

double Bot::nearby_tower_hit(const Tank& tank) const {
    // Calculate the price of turning away from an almost-open lane.
    double first_hit = INF;
    for (double radius : {1.5, 3.0, 4.5}) {
        for (int i = 0; i < 16; ++i) {
            double angle = i * PI / 8;
            Vec point = tank.pos + Vec{std::cos(angle), std::sin(angle)} * radius;
            TowerShot shot = plan_tower_shot(point, tank.role == "heavy", true);
            if (!shot.impact || !clear_path(tank.pos, point)) continue;
            double arrival = std::max(radius / tank.speed, tank.reload / 10.0) + shot.impact / 10.0;
            first_hit = std::min(first_hit, arrival);
        }
    }
    return std::max(first_hit, towers[1-side].shield / 10.0);
}

double Bot::tank_incoming_risk(const Tank& attacker, Vec point, int arrival) const {
    if (attacker.role == "heavy" || attacker.reload > arrival + 3) return 0;
    Vec muzzle{std::cos(attacker.turret), std::sin(attacker.turret)};
    Vec origin = attacker.pos + attacker.velocity * std::min(arrival, 3);
    Vec ray = point - origin;
    double gap = ray.length();
    if (gap < 0.5 || gap > 12.92 || !clear_shot(origin, point)) return 0;
    double aim = dot(muzzle, ray.unit());
    if (aim <= 0.80) return 0;
    return (aim - 0.80) * (attacker.role == "assault" ? 24.0 : 16.0);
}

bool Bot::incoming_mortar_targets(const Tank& ally, int horizon) const {
    for (const Artillery& shell : artillery) {
        if (shell.ticks > horizon) continue;
        Vec predicted = ally.pos + ally.velocity * shell.ticks;
        if (mortar_damage_at(distance(predicted, shell.pos)) > 0) return true;
    }
    return false;
}

bool Bot::threatens_sieger(const Tank& enemy, const Tank& ally) const {
    Vec toward = ally.pos - enemy.pos;
    const double gap = toward.length();
    if (enemy.role == "heavy")
        return incoming_mortar_targets(ally, 8) ||
            (gap < 3.8 && clear_shot(enemy.pos, ally.pos));
    if (gap > 4.2 || !clear_shot(enemy.pos, ally.pos)) return false;
    if (gap < 1.65) return true;
    const double aim = std::atan2(toward.y, toward.x);
    const int ready = enemy.reload_known ? std::max(1, enemy.reload) : 1;
    int turn = int(std::ceil(std::abs(angle_difference(aim, enemy.turret)) / (PI / 5)));
    return turn <= ready + 1 || dot(enemy.velocity - ally.velocity, toward.unit()) > 0.04;
}

const Tank* Bot::siege_pursuer(const Tank& tank) const {
    const Tank* pursuer = nullptr;
    double closest = INF;
    for (const Tank& enemy : enemies) {
        double gap = distance(tank.pos, enemy.pos);
        if (gap < closest && threatens_sieger(enemy, tank)) {
            closest = gap;
            pursuer = &enemy;
        }
    }
    return pursuer;
}

double Bot::pursuit_exposure(const Tank& pursuer, Vec point, double frames) const {
    Vec origin = pursuer.pos + pursuer.velocity * std::min(5.0, frames);
    if (!free_point(origin)) origin = pursuer.pos;
    const double gap = distance(origin, point);
    if (gap >= 4.2 || !clear_shot(origin, point)) return 0;
    return 4.2 - gap;
}

Vec Bot::scout_screen(const Tank& scout, const std::vector<Vec>& assigned) const {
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

ScoutCover Bot::plan_scout_cover(const Tank& scout) const {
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
            const double crossing = segment_distance(scout.pos - assault->pos, point - assault_future);
            const double angle_quality = 1.0 - std::abs(dot(attack, offset.unit()));
            const double value = (5.0 - gap) * 2.2 + (100.0 - assault->hp) / 36.0
                + 2.0 * angle_quality - 3.5 * std::max(0.0, 0.92 - crossing)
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

bool Bot::rescue_assault(const Tank& scout, const Tank& assault, ScoutCover& escort) const {
    if (!escort.target || !threatens_sieger(*escort.target, assault)) return false;
    const Tank& attacker = *escort.target;
    const Vec toward_ally = assault.pos - attacker.pos;
    const double gap = toward_ally.length();
    const double damage = attacker.role == "assault" ? 24.0 : 16.0;
    const double start_delay = attacker.reload_known ? std::max(1, attacker.reload) : 1;
    const double must_reply = start_delay + 15 * (std::ceil(assault.hp / damage) - 1.0);
    const double escort_arrival = distance(scout.pos, escort.waypoint) * 10.0 / scout.speed;
    const DuelShot scout_reply = duel_shot(scout, escort.waypoint, attacker);
    const DuelShot assault_reply = duel_shot(assault, assault.pos, attacker);
    double pair_damage = (scout_reply.impact && std::max(escort_arrival, double(scout_reply.impact)) <= 15)
        ? scout_reply.damage : 0.0;
    if (assault_reply.impact && assault_reply.impact <= 15) pair_damage += assault_reply.damage;
    const bool finish_together = !attacker.shielded && !attacker.guarded &&
        pair_damage >= attacker.hp && pair_damage > assault_reply.damage;
    if (finish_together) return true;
    if (gap > 4.2 || (assault.hp > 75 && !scout.shielded && !scout.skill_ready)) return false;

    // Approach the line from the side so the scout absorbs a shot and leaves
    // the assault's route open. Both tanks can fire through each other.
    if (scout.shielded || scout.skill_ready || scout.hp > damage * 3.0) {
        const Vec forward = toward_ally.unit();
        const Vec across{-forward.y, forward.x};
        double best = INF;
        for (double fraction : {0.35, 0.5, 0.65}) {
            for (double shift : {0.0, -0.26, 0.26}) {
                Vec point = attacker.pos + toward_ally * fraction + across * shift;
                const double arrival = distance(scout.pos, point) * 10.0 / scout.speed;
                if (arrival > std::min(12.0, must_reply + 1.0) ||
                    !clear_path(scout.pos, point) || !clear_shot(point, attacker.pos)) continue;
                const double advance = std::min(arrival * 0.1 * assault.speed, 1.4);
                const Vec attack_next = attacker.pos + attacker.velocity * std::min(arrival, 5.0);
                const Vec assault_next = assault.pos + assault.velocity * std::min(arrival, 5.0);
                const Vec assault_path = assault_next + (towers[1 - side].pos - assault_next).unit() * advance;
                if (segment_distance(assault.pos - point, assault_path - point) < 0.9 ||
                    distance(attack_next, point) < 0.9 ||
                    segment_distance(scout.pos - attacker.pos, point - attack_next) < 0.76) continue;
                const double cost = arrival + 8.0 * segment_distance(point - attack_next, point - assault_next);
                if (cost < best) { best = cost; escort.waypoint = point; }
            }
        }
        if (best < INF) return true;
    }
    return scout_reply.impact > 0 && escort_arrival <= must_reply &&
        !attacker.shielded && !attacker.guarded && assault.hp <= damage * 3.0 &&
        (pair_damage > 0 || (attacker.reload_known && attacker.reload > scout_reply.impact));
}

// Aim for the approach to our tower. Replan from actual observations on
// every tick, especially as the assault rounds a wall or passes the scout.
bool Bot::cut_off_assault(const Tank& scout, const Tank& enemy, Vec predicted, Vec& waypoint) const {
    const Vec home = (towers[side].pos - predicted).unit();
    const Vec across{-home.y, home.x};
    const Vec intercept = predicted + home * 1.65;
    double best_cost = INF;
    for (double forward : {2.2, 1.7, 1.2}) {
        for (double offset : {0.0, 0.9, -0.9, 1.7, -1.7}) {
            const Vec point = predicted + home * forward + across * offset;
            if (distance(point, predicted) < 1.25 || !clear_path(scout.pos, point) ||
                !clear_shot(point, predicted) || resource_blocks(point, predicted, 0.04)) continue;
            const double travel = distance(scout.pos, point);
            const int arrival = std::max(1, int(std::ceil(travel * 10.0 / scout.speed)));
            const double risk = tank_incoming_risk(enemy, point, arrival);
            const double cost = travel + 0.75 * distance(point, intercept) + 0.4 * risk;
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

// A close target can disappear by crossing a grass edge one step away.
// Enter the same patch beside its last position instead of chasing a screen.
bool Bot::recover_contact(const Tank& scout, Vec& entry) {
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

// A close scout on the wrong side of an assault still leaves the entire
// tower exposed. Stay on the home side and slide around a crossing runner.
bool Bot::screen_assault(const Tank& scout, const Tank& runner, Vec& goal) const {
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
    for (double depth : {1.6, 2.2, 2.8}) {
        for (double shift : {0.0, -0.9, 0.9, -1.5, 1.5}) {
            const Vec point = contact + forward * depth + lateral * shift;
            if (distance(point, contact) < 1.25 || !clear_path(scout.pos, point) ||
                !clear_shot(point, contact)) continue;
            if (segment_distance(scout.pos - runner.pos, point - contact) < 0.75) continue;
            const double travel = distance(scout.pos, point);
            const int arrival = std::max(1, int(std::ceil(travel * 10.0 / scout.speed)));
            const double risk = tank_incoming_risk(runner, point, arrival);
            const double cost = travel + 2.5 * std::abs(shift) + 0.45 * depth + 0.4 * risk;
            if (cost < best) { best = cost; goal = point; }
        }
    }
    return best < INF;
}

ScoutCover Bot::intercept_sieger(const Tank& scout) {
    const Tower& tower = towers[1 - side];
    const TowerShot shot = plan_tower_shot(scout.pos, false, true);
    const Tower& home = towers[side];
    bool enemy_assault_at_home = false;
    for (const Tank& enemy : enemies) {
        if (enemy.role != "assault" || enemy.shielded || distance(scout.pos, enemy.pos) > 12.0)
            continue;
        if (distance(enemy.pos, home.pos) <= 13.85 && clear_shot(enemy.pos, home.pos)) {
            enemy_assault_at_home = true;
            break;
        }
    }
    // Keep the opening tower volley unless an assault is already in a clear shot window on our tower.
    if (shot.impact && (tower.locks == 0 ||
        (tower.hp - tower.locks * 75.0 <= 10.0 && scout.reload <= 1 && tower.shield <= shot.impact)) &&
        !enemy_assault_at_home) return {};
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
        const double home_gap = to_home.length();
        const double closing = dot(enemy.velocity, to_home.unit());
        const bool direct_home_threat = home_gap <= 13.85 && clear_shot(enemy.pos, towers[side].pos);
        const bool incoming_assault = enemy.role == "assault" && gap <= 12.0 &&
            home_gap <= 20.0 && (closing > 0.05 || direct_home_threat || tracking) &&
            (tracking || direct_home_threat || (tick < 145 && tower.locks >= 2 && !shot.impact));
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
            scout.hp <= 24.0 * (hits + support)) continue;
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
            for (double range : {1.65, 2.1, 2.8, 3.6, 4.6}) {
                const Vec point = predicted + radial * range;
                if (!clear_path(scout.pos, point) || !clear_shot(point, predicted) ||
                    resource_blocks(point, predicted + radial * 0.42, 0.08)) continue;
                const double travel = distance(scout.pos, point);
                const int arrival = std::max(1, int(std::ceil(travel * 10.0 / scout.speed)));
                double incoming = tank_incoming_risk(enemy, point, arrival);
                for (const Tank& other : enemies)
                    if (other.id != enemy.id)
                        incoming += 0.5 * tank_incoming_risk(other, point, arrival);
                const bool close_advantage = finisher || incoming_assault || scout.shielded ||
                    (scout.skill_ready && scout.hp > 32.0) ||
                    (enemy.reload_known && enemy.reload > arrival + 3) ||
                    (enemy.role != "heavy" && scout.hp >= enemy.hp + 32.0);
                double preferred_range = close_advantage ? 2.0 :
                    enemy.role == "heavy" ? 3.4 : 2.8;
                if (incoming >= 12.0) preferred_range = std::max(preferred_range, 3.4);
                const double cost = travel + 0.95 * std::abs(range - preferred_range) + 0.5 * incoming;
                if (cost < shortest) { shortest = cost; waypoint = point; }
            }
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

Defense Bot::plan_defense() {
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
            // Keep the assault tank on its siege lane unless it can finish the attacker or the attacker is at the tower.
            const bool urgent_assault_intercept = enemy.hp <= shot_damage || tower_gap <= 4.5;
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

DuelShot Bot::duel_shot(const Tank& tank, Vec origin, const Tank& enemy) const {
    const bool heavy = tank.role == "heavy";
    Vec predicted = enemy.pos;
    int impact = 0;
    for (int pass = 0; pass < 3; ++pass) {
        Vec offset = predicted - origin;
        double turn = std::abs(angle_difference(std::atan2(offset.y, offset.x), tank.turret));
        int launch = std::max({1, tank.reload, int(std::ceil(turn / (PI / 5)))});
        double gap = offset.length();
        impact = launch + (heavy ? std::max(5, int(std::ceil(std::min(9.0, gap) / 0.9)))
                                  : std::max(0, int(std::ceil((gap - 0.92) / 1.2)) - 1));
        // Stop extrapolating at walls or the tower, and avoid long forecasts while reloading.
        Vec delta = enemy.velocity * std::min(impact, 12);
        predicted = enemy.pos;
        int steps = std::max(1, int(std::ceil(delta.length()/0.32)));
        for (int i = 1; i <= steps; ++i) {
            Vec next = enemy.pos + delta * (double(i) / steps);
            if (!free_point(next)) break;
            predicted = next;
        }
    }
    Vec offset = predicted - origin;
    double gap = offset.length();
    if (heavy) {
        if (gap > 11.45) return {};
        Vec aim = gap > 9 ? origin + offset * (9.0 / gap) : predicted;
        std::vector<std::pair<const Tank*, Vec>> targets;
        targets.reserve(enemies.size());
        for (const Tank& target : enemies) {
            Vec future = target.id == enemy.id
                ? predicted
                : target.pos + target.velocity * std::min(impact, 12);
            if (target.id != enemy.id) {
                const int samples = std::max(1, int(std::ceil(distance(target.pos, future) / 0.32)));
                for (int step = 1; step <= samples; ++step) {
                    Vec point = target.pos + (future - target.pos) * (double(step) / samples);
                    if (!free_point(point)) {
                        future = target.pos + (future - target.pos) * (double(step - 1) / samples);
                        break;
                    }
                }
            }
            targets.push_back({&target, future});
        }
        std::vector<Vec> candidates;
        auto add_landing = [&](Vec point) {
            Vec toward = point - origin;
            if (toward.length() >= 1.005) {
                candidates.push_back(point);
                return;
            }
            // Point-blank targets are still inside a minimum-range blast.
            const double bearing = toward.length() > 0.01
                ? std::atan2(toward.y, toward.x) : tank.turret;
            for (double turn : {0.0, PI/4, -PI/4, PI/2, -PI/2, PI}) {
                const double angle = bearing + turn;
                candidates.push_back(origin + Vec{std::cos(angle), std::sin(angle)} * 1.005);
            }
        };
        add_landing(aim);
        for (const auto& target : targets) add_landing(target.second);
        for (size_t i = 0; i < targets.size(); ++i) {
            for (size_t j = i + 1; j < targets.size(); ++j) {
                if (distance(targets[i].second, targets[j].second) <= 5.0)
                    add_landing((targets[i].second + targets[j].second) * 0.5);
            }
        }
        Vec best_aim = aim;
        double best_value = -1;
        double best_target_damage = 0;
        double best_total_damage = 0;
        for (Vec candidate : candidates) {
            double shot_gap = distance(origin, candidate);
            if (shot_gap < 1.0 || shot_gap > 9.0 + 1e-8 ||
                candidate.x < 0.4 || candidate.x >= width - 0.4 ||
                candidate.y < 0.4 || candidate.y >= height - 0.4) continue;
            double total_damage = 0;
            double target_damage = 0;
            double value = 0;
            for (const auto& target : targets) {
                double damage = mortar_damage_at(distance(candidate, target.second));
                if (damage <= 0) continue;
                total_damage += damage;
                value += damage;
                if (target.first->id == enemy.id) target_damage = damage;
                if (damage >= target.first->hp) value += 12.0;
            }
            if (value > best_value) {
                best_value = value;
                best_aim = candidate;
                best_target_damage = target_damage;
                best_total_damage = total_damage;
            }
        }
        if (best_value <= 0) return {};
        const double selected_turn = std::abs(angle_difference(
            std::atan2(best_aim.y - origin.y, best_aim.x - origin.x), tank.turret));
        const int selected_launch = std::max({
            1, tank.reload, int(std::ceil(selected_turn / (PI / 5)))
        });
        const int selected_flight = std::max(5, int(std::ceil(distance(origin, best_aim) / 0.9)));
        return {best_aim, best_target_damage, selected_launch + selected_flight, best_total_damage};
    }
    if (gap > 12.92 || !clear_shot(origin, predicted)) return {};
    Vec muzzle = origin + offset.unit() * 0.5;
    if (resource_blocks(origin, predicted - offset.unit() * 0.42, 0.02)) return {};
    for (const Tank& other : enemies) {
        if (other.id == enemy.id) continue;
        double along = dot(other.pos - muzzle, offset.unit());
        if (along <= 0 || along >= gap - 0.92) continue;
        Vec screen = other.pos + other.velocity * (along / 1.2);
        if (segment_distance(muzzle - screen, predicted - screen) <= 0.42) return {};
    }
    const double damage = tank.role == "assault" ? 24.0 : 16.0;
    return {predicted, damage, impact, damage};
}

DuelShot Bot::escort_shot(const Tank& tank, Vec origin, bool supporting_siege, bool reserve_for_tower) const {
    DuelShot best;
    double best_value = 0;
    for (const Tank& enemy : enemies) {
        if (enemy.shielded || distance(origin, enemy.pos) > 10.5) continue;
        DuelShot shot = duel_shot(tank, origin, enemy);
        if (!shot.damage || shot.impact > 17) continue;
        Vec gun{std::cos(enemy.turret), std::sin(enemy.turret)};
        for (const Tank& ally : allies) {
            if (ally.id == tank.id || ally.role == "scout") continue;
            bool mortar_relief = enemy.role == "heavy" && incoming_mortar_targets(ally, 8);
            bool relief = threatens_sieger(enemy, ally) && shot.impact <= (mortar_relief ? 10 : 7) &&
                (mortar_relief || ally.hp <= 48 || (ally.role == "heavy" && ally.hp < 85 &&
                !plan_tower_shot(ally.pos, true, true).impact));
            if (reserve_for_tower && !relief) continue;
            Vec offset = ally.pos - enemy.pos;
            double along = dot(offset, gun);
            double across = std::abs(offset.x * gun.y - offset.y * gun.x);
            bool pinned = offset.length() < 2.8 &&
                (along > 0.2 || offset.length() < 1.35) &&
                clear_shot(enemy.pos, ally.pos);
            bool aimed = along > 0 && along <= (enemy.role == "heavy" ? 11.5 : 12.9) &&
                across < (enemy.role == "heavy" ? 2.5 : 1.25) &&
                (enemy.role == "heavy" || clear_shot(enemy.pos, ally.pos));
            if (!relief && !pinned && (supporting_siege || tank.role != "scout" || enemy.role == "scout" ||
                !aimed || plan_tower_shot(ally.pos, ally.role == "heavy", true).impact)) continue;
            double value = (relief ? 4.0 : pinned ? 2.0 : 1.0) * (ally.role == "heavy" ? 1.4 : 1.0) *
                (ally.hp < 65 ? 1.3 : 1.0) / (enemy.hp + 2 * shot.impact);
            if (value > best_value) { best_value = value; best = shot; }
        }
    }
    return best;
}

// Spend one reload on the approach when it fits before the first tower volley.
// The heavy can reach the tower edge earlier but needs to close to 9.5 for full damage.
DuelShot Bot::approach_volley(const Tank& tank, Vec origin, Vec waypoint) const {
    const bool heavy = tank.role == "heavy";
    if (tank.role == "scout" || tank.burst || tank.reload > 4 || tick > 65) return {};
    const Tower& tower = towers[1 - side];
    if (tower.hp < 300) return {};
    const double gap = distance(origin, tower.pos);
    const int cycle = heavy ? 35 : 15;
    const double stride = 0.1 * std::max(tank.speed, 2.5);
    double travel = std::max(0.0, gap - (heavy ? 9.5 : 13.85));
    if (travel < cycle * stride && !heavy) {
        // A corner can block a direct gun even from within nominal tower range.
        if (plan_tower_shot(origin, false, false).impact) return {};
        const Vec route = (waypoint - origin).unit();
        for (double d = travel; d < cycle * stride; d += 0.45) {
            const Vec station = origin + route * d;
            if (!clear_path(origin, station)) break;
            if (plan_tower_shot(station, false, false).impact) return {};
        }
        // A short waypoint gives too little evidence about the far side of the turn.
        if (distance(origin, waypoint) < 1.0 || gap < 14.8) return {};
        travel = cycle * stride;
    }
    if (heavy && travel < cycle * stride) {
        // Measure the extra leg around a wall if a straight approach is impossible.
        const Vec nearest = origin + (tower.pos - origin).unit() * travel;
        if (!clear_path(origin, nearest) && clear_path(origin, waypoint)) {
            travel = distance(origin, waypoint) + std::max(0.0, distance(waypoint, tower.pos) - 9.5);
        }
    }
    const double delay = std::max(0.0, cycle - travel / stride);
    if (delay > 6.0 || (heavy && tick > 47)) return {};
    const auto entry = opening_plan.find(tank.id);
    if (entry != opening_plan.end() && tick + cycle > entry->second->count - 5) return {};
    DuelShot best;
    double best_value = 0;
    for (const Tank& enemy : enemies) {
        if (enemy.shielded || enemy.role == "scout") continue;
        const DuelShot candidate = duel_shot(tank, origin, enemy);
        if (!candidate.impact || candidate.damage < 16) continue;
        const double priority = enemy.role == "assault" ? 1.25 : 1.0;
        const double value = priority * candidate.damage + 0.5 * (candidate.total_damage - candidate.damage)
            - 0.35 * candidate.impact - delay * 3.0;
        if (value > best_value) { best = candidate; best_value = value; }
    }
    return best;
}

const Tank* Bot::select_enemy(const Tank& tank) const {
    const Tank* best = nullptr;
    double best_score = INF;
    for (const Tank& enemy : enemies) {
        double gap = distance(tank.pos, enemy.pos);
        bool can_shoot = tank.role == "heavy" || clear_shot(tank.pos, enemy.pos);
        double score = gap + (can_shoot ? 0.0 : 5.0);
        score -= clamp((50.0 - enemy.hp) / 20.0, 0.0, 1.0) * 1.5;
        score -= std::max(0.0, 7.0 - distance(enemy.pos, towers[side].pos)) * 0.25;
        if (score < best_score) {
            best_score = score;
            best = &enemy;
        }
    }
    return best;
}

}  // namespace zcy
