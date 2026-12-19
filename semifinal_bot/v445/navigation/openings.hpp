#pragma once

inline Vec Bot::map_lane_point(Vec point) const {
    if (side == 0) return point;
    bool rotated = resource_points.size() == 2 &&
        std::abs(resource_points[0].y - resource_points[1].y) > 0.01;
    return {width - point.x, rotated ? height - point.y : point.y};
}

inline bool Bot::team_approach(const Tank& tank, Vec& goal) {
    if (!team_lane || tick > 115 || tank.hp <= 48 || stalled_ticks[tank.id] >= 5 ||
        towers[1-side].locks < 3 || plan_tower_shot(tank.pos, tank.role == "heavy", true).impact)
        return false;
    const int role = tank.role == "scout" ? 0 : tank.role == "assault" ? 1 : 2;
    if (role == 0 && (tick > 52 || tick - last_contact < 7)) return false;
    for (const Tank& e : enemies) {
        if (role == 0 && e.role == "assault") return false;
        if (e.role != "heavy" && distance(tank.pos, e.pos) < 2.8 && clear_shot(tank.pos, e.pos))
            return false;
    }
    auto path = team_lane->points[role];
    int& index = lane_cursor[role];
    double nearest = INF;
    int join = index;
    for (int i = index; i <= std::min(index + 6, 32); ++i) {
        const double gap = distance(tank.pos, path[i]);
        if (gap <= nearest) { join = i; nearest = gap; }
    }
    if (nearest > 2.4) return false;
    index = join;
    for (int i = std::min(32, index + 5); i > index; --i) {
        if (distance(tank.pos, path[i]) < .22 || !clear_path(tank.pos, path[i]) ||
            enemy_blocks_path(tank, path[i])) continue;
        goal = path[i];
        return true;
    }
    if (role == 1 && round_lane_corner(tank, index, goal)) {
        corner_tick = tick;
        return true;
    }
    return false;
}

inline bool Bot::scout_approach(const Tank& tank, Vec& goal) const {
    if (tick >= 51 || tank.role != "scout" || tick - last_contact <= 6) return false;
    for (const Tank& enemy : enemies)
        if (enemy.role == "assault" || distance(tank.pos, enemy.pos) < 4.0) return false;
    for (const ScoutRoute& route : scout_routes) {
        if (route.side != side || field_name != route.field) continue;
        int index = tick / scout_stride;
        if (index >= route.count) return false;
        // Clear the home tower on the demonstrated side before looking ahead.
        // A chord between two valid samples can cut through its collision radius.
        if (tick < 12 && route.count > 6) {
            const Vec home = towers[side].pos;
            const double across = route.points[6].y > home.y ? 1.0 : -1.0;
            const double forward = side ? -1.0 : 1.0;
            if (forward * (home.x - tank.pos.x) > 0.1 && across * (tank.pos.y - home.y) < 1.92) {
                goal = tank.pos + Vec{forward * 1.6, across * 2.72};
                return true;
            }
        }
        while (index > 0 && distance(tank.pos, route.points[index]) > 2.8 &&
               distance(tank.pos, route.points[index-1]) < distance(tank.pos, route.points[index])) --index;
        if (distance(tank.pos, route.points[index]) > 3.5) return false;
        for (int i = std::min(index + 5, route.count - 1); i > index; --i) {
            const Vec next = route.points[i];
            if (distance(tank.pos, next) < 0.3 || !clear_path(tank.pos, next) ||
                enemy_blocks_path(tank, next)) continue;
            goal = next;
            return true;
        }
    }
    return false;
}

inline bool Bot::coordinated_opening(const Tank& tank, Vec& goal) const {
    if (tick >= 128 || tank.hp <= 48 ||
        plan_tower_shot(tank.pos, tank.role == "heavy", true).impact) return false;
    for (const SiegeOpening& plan : siege_openings) {
        if (field_name != plan.field || tank.role != plan.role) continue;
        const int now = tick / siege_stride;
        if (now >= plan.count || distance(tank.pos, map_lane_point(plan.points[now])) > 3.2)
            return false;
        // The mortar can fire through walls. Keep a faster independent route when
        // the demonstration sends it far around an obstacle for the other two cars.
        if (tank.role == "heavy") {
            double recorded = (plan.count - 1 - now) * siege_stride * tank.speed / 10.0;
            for (const Approach& other : approaches) {
                if (tank.role != other.role || field_name != other.field) continue;
                int join;
                if (approach_cost(tank, other, join) + 2.0 < recorded) return false;
            }
        }
        // Join a clear point ahead on the recorded lane and keep reacting to traffic.
        for (int i = std::min(now + 3, plan.count - 1); i >= std::max(0, now - 1); --i) {
            Vec point = map_lane_point(plan.points[i]);
            double gap = distance(tank.pos, point);
            if (gap < 0.22 || gap > 4.5 || !clear_path(tank.pos, point)) continue;
            if (enemy_blocks_path(tank, point)) continue;
            goal = point;
            return true;
        }
        return false;
    }
    return false;
}
