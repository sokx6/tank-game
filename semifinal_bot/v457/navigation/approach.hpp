#pragma once

inline double Bot::tower_hit_time(const Tank& tank, Vec origin, const TowerShot& shot, double travel) const {
    const Vec direction = shot.aim - origin;
    const double heading = std::atan2(direction.y, direction.x);
    const double turn = std::ceil(std::abs(angle_difference(heading, tank.turret)) / (PI / 5));
    const double arrival = std::ceil(travel * 10.0 / tank.speed);
    const double opening = towers[1 - side].shield - shot.impact + 1;
    return std::max({1.0, arrival, turn, double(tank.reload), opening}) + shot.impact - 1;
}

inline bool Bot::approach_assault_lane(const Tank& tank, Vec& goal, double& hit_time) {
    if (tank.role != "assault" || plan_tower_shot(tank.pos, false, true).impact) return false;
    const AssaultRoute* best_route = nullptr;
    int best_join = 0;
    double best_cost = INF;
    // Follow a passable segment ahead. Joining the nearest sample behind
    // a turn charges a fictitious return trip and can discard a good lane.
    for (const AssaultRoute& track : assault_routes) {
        if (track.side != side || field_name != track.field) continue;
        int join = -1;
        double nearest = INF;
        const int start = &track == assault_route ? assault_cursor : 0;
        for (int i = start; i < track.count; ++i) {
            double gap = distance(tank.pos, track.points[i]);
            if (gap < 4.7 && gap < nearest && clear_path(tank.pos, track.points[i])) {
                nearest = gap;
                join = i;
            }
        }
        if (join < 0) continue;
        const int horizon = std::min(join + 5, track.count - 1);
        for (int i = horizon; i > join; --i) {
            if (distance(tank.pos, track.points[i]) <= 3.5 && clear_path(tank.pos, track.points[i]) &&
                !enemy_blocks_path(tank, track.points[i])) {
                join = i;
                break;
            }
        }
        double exposure = 0, path_length = 0;
        Vec from = tank.pos;
        Vec waypoint = tank.pos;
        double first_hit = INF;
        bool reachable = true;
        for (int i = join; i < track.count; ++i) {
            Vec point = track.points[i];
            double leg = distance(from, point);
            // Rounded four-tick samples can clip a corner. Require a clear path to the
            // actual waypoint, but let a later section bend around the corner.
            if (path_length < 7.0 && !clear_path(from, point) &&
                (i == join || !free_point(point, 0.375) || !free_point((from + point) * 0.5, 0.35))) {
                reachable = false;
                break;
            }
            path_length += leg;
            if (path_length < 7.0) {
                for (const auto* group : {&allies, &enemies}) {
                    for (const Tank& other : *group) {
                        if (other.id == tank.id) continue;
                        Vec future = other.pos + other.velocity * std::min(5.0, path_length * 4);
                        double clearance = segment_distance(from - future, point - future);
                        exposure += std::min(1.0, leg) * std::max(0.0, 1.65 - clearance) *
                                    (other.side == side ? 3.0 : 7.0);
                    }
                }
                if (leg > 0.05) {
                    const double arrival = 10.0 * (path_length - leg / 2) / tank.speed;
                    for (const Tank& enemy : enemies) {
                        if (enemy.role == "heavy" || enemy.reload > arrival + 6) continue;
                        exposure += std::min(leg, 2.0) * pursuit_exposure(enemy, (from + point) * 0.5, arrival);
                    }
                }
            }
            if (distance(tank.pos, point) <= 3.5 && clear_path(tank.pos, point) &&
                !enemy_blocks_path(tank, point)) waypoint = point;
            const TowerShot shot = plan_tower_shot(point, false, path_length < 2.0);
            if (shot.impact) {
                first_hit = tower_hit_time(tank, point, shot, path_length);
                break;
            }
            from = point;
        }
        if (!reachable || first_hit >= INF || distance(waypoint, tank.pos) < 0.18) continue;
        const double cost = first_hit + 2.0 * exposure - (&track == assault_route ? 8.0 : 0.0);
        if (cost < best_cost) {
            best_cost = cost;
            best_route = &track;
            best_join = join;
            goal = waypoint;
            hit_time = cost;
        }
    }
    assault_route = best_route;
    assault_cursor = best_join;
    return best_route != nullptr;
}

inline double Bot::approach_cost(const Tank& tank, const Approach& path, int& join) const {
    const bool heavy = tank.role == "heavy";
    int last = std::min(path.length - 1, tick / 10 + 3);
    join = -1;
    for (int i = last; i >= 0; --i) {
        Vec point = map_lane_point(path.points[i]);
        if (distance(tank.pos, point) <= 5.5 && clear_path(tank.pos, point)) {
            join = i;
            break;
        }
    }
    if (join < 0) return INF;
    Vec from = tank.pos;
    double length = 0, exposure = 0;
    for (int i = join; i < path.length; ++i) {
        Vec to = map_lane_point(path.points[i]);
        double leg = distance(from, to);
        if (length < 10 && leg > 0.05) {
            for (const Tank& enemy : enemies) {
                Vec predicted = enemy.pos + enemy.velocity * std::min(6.0, (length + leg/2) * 10 / tank.speed);
                double gap = segment_distance(from - predicted, to - predicted);
                if (gap >= 4.0 || !clear_shot(predicted, (from + to) * 0.5)) continue;
                double blocked = std::max(0.0, 1.8 - gap);
                exposure += std::min(leg, 2.5) * (0.32 * (4.0 - gap) + 1.2 * blocked);
            }
        }
        length += leg;
        TowerShot shot = plan_tower_shot(to, heavy, false);
        if (shot.impact) return length + exposure + shot.impact * tank.speed / 10.0;
        from = to;
    }
    // Intact doors can hide a lane until another vehicle opens them.
    return length + exposure + 4.0;
}

inline bool Bot::follow_approach(const Tank& tank, Vec& waypoint) {
    if (tick > 160 || tick < bypass_until[tank.id] ||
        plan_tower_shot(tank.pos, tank.role == "heavy", true).impact)
        return false;
    const Approach* previous = approach_plan[tank.id];
    const Approach* chosen = nullptr;
    int entry = 0;
    double best_cost = INF;
    auto consider = [&](const Approach& path, bool team_path) {
        if (field_name != path.field || tank.role != path.role) return;
        // Samples are one second apart. A fast known lane can beat a fresh
        // grid route, especially across narrow bridges.
        if (tank.role == "assault" && path.length > 8) return;
        int join;
        double cost = approach_cost(tank, path, join);
        if (join < 0) return;
        for (const Tank& ally : allies) {
            auto it = approach_plan.find(ally.id);
            if (ally.id == tank.id || it == approach_plan.end() || !it->second) continue;
            const Approach& other = *it->second;
            double spread = distance(path.points[path.length-1], other.points[other.length-1]);
            cost += std::max(0.0, 2.5 - spread);
        }
        if (team_path) cost -= 0.75;
        if (&path == previous) cost -= 1.5;
        if (cost < best_cost) { chosen = &path; best_cost = cost; entry = join; }
    };
    for (const Approach& path : team_approaches) consider(path, true);
    for (const Approach& path : approaches) consider(path, false);
    if (!chosen) return false;
    if (chosen != previous) {
        approach_plan[tank.id] = chosen;
        approach_index[tank.id] = entry;
    }
    const Approach* plan = approach_plan[tank.id];
    if (!plan) return false;
    int& index = approach_index[tank.id];
    // Consume a reached waypoint even when a wall hides the next one.
    while (index < plan->length &&
           distance(tank.pos, map_lane_point(plan->points[index])) <= 0.8) ++index;
    if (index == plan->length) return false;
    int furthest = index;
    double expected = std::min(18.0, tick / 10.0 + 1.5);
    for (int i = index; i < std::min(plan->length, index + 5); ++i) {
        if (i > expected) break;
        Vec point = map_lane_point(plan->points[i]);
        if (distance(tank.pos, point) <= 4.7 && clear_path(tank.pos, point) &&
            free_point(point)) furthest = i;
    }
    index = furthest;
    waypoint = map_lane_point(plan->points[index]);
    // After a respawn or a large displacement, use the normal siege planner.
    return distance(tank.pos, waypoint) <= 8.0;
}

inline const OpeningLane* Bot::select_opening(const Tank& tank) const {
    const OpeningLane* best = nullptr;
    double best_cost = INF;
    for (const OpeningLane& lane : opening_lanes) {
        if (field_name != lane.field || tank.role != lane.role) continue;
        Vec station = map_lane_point(lane.points[3]);
        double cost = 0.5 * distance(tank.pos, station);
        // Routes are ordered by how early repeated shots were observed.
        if (best) cost += 1.5;
        for (const Tank& enemy : enemies) {
            double gap = distance(station, enemy.pos);
            if (gap < 8 && (enemy.role == "heavy" || clear_shot(enemy.pos, station)))
                cost += 7 - 0.7 * gap;
        }
        if (cost < best_cost) { best_cost = cost; best = &lane; }
    }
    return best;
}
