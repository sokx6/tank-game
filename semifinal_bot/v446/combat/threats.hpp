#pragma once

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
    // A scout can fire reliably a little beyond the old 4.2-grid cutoff.
    // Keeping the longer range only for scouts prevents distant assault
    // hulls from pulling the siege runner off its lane too early.
    const double threat_range = enemy.role == "scout" ? 5.4 : 4.2;
    if (gap > threat_range || !clear_shot(enemy.pos, ally.pos)) return false;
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
