#pragma once

#include "../bot.hpp"

namespace zcy {

inline double Bot::estimated_time(int owner) const {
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

inline double Bot::nearby_tower_hit(const Tank& tank) const {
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

inline double Bot::tank_incoming_risk(const Tank& attacker, Vec point, int arrival) const {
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

inline bool Bot::incoming_mortar_targets(const Tank& ally, int horizon) const {
    for (const Artillery& shell : artillery) {
        if (shell.ticks > horizon) continue;
        Vec predicted = ally.pos + ally.velocity * shell.ticks;
        if (mortar_damage_at(distance(predicted, shell.pos)) > 0) return true;
    }
    return false;
}

inline bool Bot::threatens_sieger(const Tank& enemy, const Tank& ally) const {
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

inline const Tank* Bot::siege_pursuer(const Tank& tank) const {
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

inline double Bot::pursuit_exposure(const Tank& pursuer, Vec point, double frames) const {
    Vec origin = pursuer.pos + pursuer.velocity * std::min(5.0, frames);
    if (!free_point(origin)) origin = pursuer.pos;
    const double gap = distance(origin, point);
    if (gap >= 4.2 || !clear_shot(origin, point)) return 0;
    return 4.2 - gap;
}

}  // namespace zcy
