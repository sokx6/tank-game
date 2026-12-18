#pragma once

#include "../bot.hpp"

namespace zcy {

// Definitions for Bot in namespace zcy.
// Search for a turn around an incoming screen before the two circles touch.
// The first leg must be driveable now. The second leg estimates how quickly
// the heavy can enter tower range on the other side of the obstruction.
inline bool Bot::advance_heavy(const Tank& tank, Vec& goal) {
    const Tower& tower = towers[1 - side];
    const double start = distance(tank.pos, tower.pos);
    if (start <= 11.5 || start > 18.5) return false;
    const Vec route = (goal - tank.pos).unit();
    const Vec forward = (tower.pos - tank.pos).unit();
    const Tank* marker = nullptr;
    double nearest = INF;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "heavy") continue;
        const Vec offset = enemy.pos - tank.pos;
        if (offset.length() > 6.0) continue;
        const Vec relative = enemy.velocity - route * 0.25;
        const double pass = segment_distance(offset, offset + relative * 9);
        if (pass > 1.75 || pass >= nearest) continue;
        if (offset.length() > 2.0 && !clear_shot(enemy.pos, tank.pos) &&
            !clear_shot(enemy.pos, goal)) continue;
        nearest = pass;
        marker = &enemy;
    }
    if (!marker) return false;

    const bool continuing = tick - heavy_heading_tick == 1 && stalled_ticks[tank.id] < 3;
    const Vec initial = marker->pos - tank.pos;
    double best = -INF;
    Vec turn, exit;
    for (int j = -1; j < 20; ++j) {
        const Vec heading = j < 0 ? route : Vec{std::cos(j * PI / 10), std::sin(j * PI / 10)};
        if (heading.length() < 0.9 || dot(heading, forward) < -0.65) continue;
        double angle = tank.heading;
        Vec p = tank.pos;
        double risk = 0;
        Vec previous_enemy = marker->pos;
        for (int step = 1; step <= 14; ++step) {
            const Vec direction = step <= 8 ? heading : (tower.pos - p).unit();
            const Vec delta = drive_step(direction, angle, 2.5);
            const Vec q = drive_position(p, delta);
            if (delta.length() > 0.1 && distance(p, q) < 0.03) break;
            Vec enemy = marker->pos + marker->velocity * std::min(step, 6);
            if (!free_point(enemy)) enemy = previous_enemy;
            const double before = distance(previous_enemy, p);
            const double gap = distance(enemy, q);
            if (gap < 0.76 && gap <= before && step <= 4) break;
            // A stopped blocker still occupies its last cell even if its last
            // measured velocity pointed past us.
            if (distance(q, marker->pos) < 0.755 && distance(q, marker->pos) < initial.length()) break;
            risk += std::max(0.0, 1.55 - gap) * (step <= 6 ? 1.6 : 0.55);
            if (step <= 8 && !clear_path(tank.pos, q)) break;
            previous_enemy = enemy;
            p = q;
            if (step == 8) exit = q;
            if (step < 8) continue;
            const double range = distance(q, tower.pos);
            const bool can_fire = range <= 11.5;
            const bool protected_lane = !clear_shot(enemy, q) && !clear_shot(marker->pos, q);
            double value = 3.5 * (start - range) + std::min(3.0, gap) - risk;
            if (can_fire) value += 8.0 - 0.4 * (step - 8);
            if (protected_lane) value += 3.5;
            if (continuing) value += 1.4 * dot(heading, heavy_heading);
            if (value > best && distance(exit, tank.pos) > 0.5) {
                best = value;
                turn = exit;
            }
        }
    }
    if (best == -INF) return false;
    heavy_heading = (turn - tank.pos).unit();
    heavy_heading_tick = tick;
    goal = turn;
    return true;
}

inline bool Bot::reposition_mortar(const Tank& tank, const Tank& pursuer, Vec& goal) const {
    const Tower& tower = towers[1 - side];
    const TowerShot current = plan_tower_shot(tank.pos, true, false);
    if (!current.impact || pursuer.role == "heavy") return false;
    const double gap = distance(pursuer.pos, tank.pos);
    const int release = std::max(tank.reload, tower.shield - current.impact + 1);
    const double damage = mortar_damage_at(distance(current.aim, tower.pos));
    const double phase = tower.hp - tower.locks * 75.0;
    const double travel = clamp(release * tank.speed / 10.0, 1.0, 4.0);
    const int guard_ready = pursuer.reload_known ? std::max(1, pursuer.reload) : 1;
    const bool exposed = clear_shot(pursuer.pos, tank.pos);
    const Vec away = (tank.pos - pursuer.pos).unit();
    const Vec across{-away.y, away.x};
    double best = 0.0;
    for (double turn : {0.0, 0.50, -0.50, 0.95, -0.95, 1.45, -1.45, 1.90, -1.90, 2.35, -2.35}) {
        const Vec direction = away * std::cos(turn) + across * std::sin(turn);
        for (double reach : {travel, travel * 0.5}) {
            const Vec point = tank.pos + direction * reach;
            if (!clear_path(tank.pos, point) || enemy_blocks_path(tank, point)) continue;
            const TowerShot next = plan_tower_shot(point, true, false);
            if (!next.impact) continue;
            const double next_damage = mortar_damage_at(distance(next.aim, tower.pos));
            if (release <= 2 && next_damage < std::min(phase, damage)) continue;
            if (tower.locks && phase <= 32.0 && !tower.shield &&
                !plan_tower_shot(after_tower_pulse(point), true, false).impact) continue;
            const Vec predicted = pursuer.pos + pursuer.velocity * std::min(5.0, reach * 10.0 / tank.speed);
            const double clearance = distance(predicted, point);
            const bool screened = !clear_shot(pursuer.pos, point) && !clear_shot(predicted, point);
            const double travel_ticks = reach * 10.0 / tank.speed;
            const double approach = std::min(1.0, guard_ready / travel_ticks);
            const Vec at_release = tank.pos + (point - tank.pos) * approach;
            const Vec guard = pursuer.pos + pursuer.velocity * std::min(guard_ready, 5);
            const bool breaks_line = exposed && !clear_shot(guard, at_release);
            if (!screened && !breaks_line && clearance < gap + 0.35) continue;
            double score = std::min(4.5, clearance) - gap + (screened ? 4.0 : 0.0)
                + 0.15 * (std::min(phase, next_damage) - std::min(phase, damage));
            if (breaks_line) score += 4.0;
            if (screened) score += 2.0 - 0.2 * travel_ticks;
            for (const Tank& other : enemies)
                if (other.id != pursuer.id) score -= tank_incoming_risk(other, point, 5);
            if (score > best) {
                best = score;
                goal = point;
            }
        }
    }
    return best > 0.0;
}

}  // namespace zcy
