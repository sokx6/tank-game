#pragma once

inline TowerShot Bot::plan_tower_shot(Vec origin, bool heavy, bool check_units, int release,
                          const Tank* launching, int planned_flight) const {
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
                // A close marker brakes or turns with our hull. Project the
                // first two steps as well, but keep the original full-damage
                // arrival frame and do not delay release to turn the gun.
                if (launching && enemy.role == "scout" && !enemy.shielded &&
                    enemy.hp <= 16 && distance(origin,enemy.pos) <= 2.15 &&
                    distance(future,center) > 2.9) {
                    const Vec near = enemy.pos + enemy.velocity * 2.;
                    const Vec point = center + (near-center).unit() * .46;
                    const Vec ray = point-origin;
                    const double r = ray.length();
                    if (r >= 1. && r <= 9. && distance(point,near) <= 2.45 &&
                        1 + std::max(5,int(std::ceil(r/.9))) == impact &&
                        std::abs(angle_difference(std::atan2(ray.y,ray.x),launching->turret)) <= PI/5)
                        return {point,impact};
                }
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
        if (check_units && lane_intercepted(start, ray, entry - muzzle, release)) return {};
        return {center + lateral * (slope * gap), std::max(1, int(std::ceil((entry - muzzle) / 1.2)))};
    };
    TowerShot direct = trace(0, 0.06);
    // On the last shield two direct shots and a burst plus a full
    // heavy hit can leave 1 HP. A slightly longer path to the side of
    // the tower can start the reload one tick earlier without moving.
    const Tower& target = towers[1-side];
    const int desired = planned_flight ? planned_flight : target.shield;
    if (launching && !target.locks && direct.impact && direct.impact < 10 &&
        desired == direct.impact+1 && launching->reload <= release &&
        !launching->burst && gap > 3.1 && launching->hp > 0) {
        const double boundary = muzzle + 1.2 * direct.impact;
        for (double offset : {.8, 1., 1.16, 1.25, 1.30, 1.33, 1.347}) {
            const double along = std::sqrt(gap*gap-offset*offset);
            const double entry = along-std::sqrt(radius*radius-offset*offset);
            if (entry < boundary+.035 || entry > boundary+1.165) continue;
            for (double sign : {-1., 1.}) {
                const TowerShot option = trace(sign*offset/along, .06);
                if (option.impact != desired) continue;
                const Vec aim = option.aim-origin;
                if (planned_flight || std::abs(angle_difference(std::atan2(aim.y, aim.x), launching->turret))
                    < PI/5-.001) return option;
            }
        }
    }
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
