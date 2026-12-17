#pragma once

#include "../bot.hpp"

namespace zcy {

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

inline bool Bot::stage_direct_volley(const Tank& tank, Vec& goal) const {
    if (tank.role == "heavy") return false;
    const Tower& tower = towers[1 - side];
    if (tower.locks > 1 || (!tower.locks && !tower.shield) ||
        (tower.shield && tank.reload > tower.shield)) return false;
    const TowerShot current = plan_tower_shot(tank.pos, false, true);
    if (!current.impact || enemy_blocks_path(tank, tank.pos + (tower.pos - tank.pos).unit() * 2.0))
        return false;
    for (const Tank& enemy : enemies)
        if (distance(enemy.pos, tank.pos) < 4.0 && clear_shot(enemy.pos, tank.pos)) return false;

    const Vec outward = (tank.pos - tower.pos).unit();
    const Vec across{-outward.y, outward.x};
    const double gap = distance(tank.pos, tower.pos);
    const bool in_position = gap >= 9.15 && gap <= 13.5;
    if (!in_position && tower.shield <= current.impact + 3) return false;
    const double current_due = tower_hit_time(tank, tank.pos, current, 0);
    double best = INF;
    auto consider = [&](Vec station) {
        if (!clear_path(tank.pos, station) || enemy_blocks_path(tank, station)) return;
        const TowerShot shot = plan_tower_shot(station, false, true);
        if (!shot.impact) return;
        const double travel = distance(tank.pos, station);
        const double travel_ticks = travel * 10 / tank.speed;
        const double first_due = tower_hit_time(tank, station, shot, travel);
        if (first_due > current_due ||
            (travel > 0.1 && travel_ticks + shot.impact + 1 > current_due)) return;
        const int reload = 15;
        const int launch = int(first_due) - shot.impact + 1;
        const double advance = reload * 0.25 + (tank.boost_cooldown <= launch + 1 ? 1.05 : 0);
        const Vec toward = (tower.pos - station).unit();
        int next_impact = shot.impact;
        const double room = std::max(0.0, distance(station, tower.pos) - 2.1);
        for (double fraction : {0.25, 0.5, 0.75, 1.0}) {
            Vec next = station + toward * std::min(room, advance * fraction);
            if (!clear_path(station, next) || enemy_blocks_path(tank, next)) break;
            TowerShot follow = plan_tower_shot(next, false, true);
            if (!follow.impact) break;
            next_impact = std::min(next_impact, follow.impact);
        }
        // Both first shells must land on time. Firing earlier from farther
        // out puts more of the reload inside the shield window.
        const double second_due = first_due + reload + next_impact - shot.impact;
        double cost = first_due + second_due + 0.06 * travel_ticks;
        for (const Tank& enemy : enemies)
            cost += tank_incoming_risk(enemy, station, int(travel_ticks) + 2);
        if (cost < best) { best = cost; goal = station; }
    };
    consider(tank.pos);
    if (tower.shield > current.impact + 5) {
        for (double step : {1.0, 2.0, 3.0, 4.0, 5.2}) {
            consider(tank.pos + outward * step);
            consider(tank.pos + (outward + across * 0.55).unit() * step);
            consider(tank.pos + (outward - across * 0.55).unit() * step);
        }
    }
    return best < INF && (in_position || tower.shield || distance(tank.pos, goal) > 0.25);
}

inline bool Bot::advance_on_tower(const Tank& tank, const std::vector<Vec>& assigned, Vec& goal) const {
    const Tower& tower = towers[1 - side];
    const bool heavy = tank.role == "heavy";
    const TowerShot current = plan_tower_shot(tank.pos, heavy, true);
    if (!current.impact) return false;
    const double gap = distance(tank.pos, tower.pos);
    const double closest = heavy ? (tower.locks ? 9.18 : 4.5) :
        tank.role == "scout" && tower.locks ? 10.4 : 2.25;
    if (gap <= closest + 0.12) {
        if (tank.role == "scout" && tower.locks && gap > 9.05 &&
            !std::any_of(enemies.begin(), enemies.end(), [&](const Tank& enemy) {
                return distance(enemy.pos, tank.pos) < 4.0 && clear_shot(enemy.pos, tank.pos);
            })) {
            goal = tank.pos;
            return true;
        }
        return false;
    }

    // From far away a loaded vehicle can launch earlier for the exact unlock
    // tick. Keep that launch window, then close the gap during its reload.
    if (!tower.locks && tank.reload <= 1 && tower.shield > current.impact) {
        goal = tank.pos;
        return true;
    }
    Vec forward = (tower.pos - tank.pos).unit();
    Vec across{-forward.y, forward.x};
    Vec current_after = tower.locks ? after_tower_pulse(tank.pos) : tank.pos;
    double post_gap = distance(current_after, tower.pos);
    bool keeps_lane = plan_tower_shot(current_after, heavy, false).impact > 0;
    double best_gain = 0.10;
    for (double angle : {0.0, 0.50, -0.50, 0.96, -0.96, 1.27, -1.27}) {
        Vec direction = forward * std::cos(angle) + across * std::sin(angle);
        for (double reach : {4.4, 2.8, 1.6, 0.8}) {
            double travel = std::min(reach, (gap - closest) / std::cos(angle));
            Vec end = tank.pos + direction * travel;
            double end_gap = distance(end, tower.pos);
            double gain = gap - end_gap;
            if (gain <= best_gain || !clear_path(tank.pos, end)) continue;
            Vec mid = tank.pos + direction * (0.5 * travel);
            if (!plan_tower_shot(mid, heavy, true).impact ||
                !plan_tower_shot(end, heavy, true).impact) continue;
            if (tower.locks && end_gap < 9.18) {
                if (end_gap > 8.95) continue;
                Vec after = after_tower_pulse(end);
                if (!plan_tower_shot(after, heavy, false).impact) continue;
                double retained_gain = post_gap - distance(after, tower.pos);
                if (keeps_lane && retained_gain < 0.10) continue;
                if (keeps_lane) gain = std::min(gain, retained_gain);
            }
            for (const auto* group : {&allies, &enemies}) {
                for (const Tank& other : *group) {
                    if (tank.id == other.id) continue;
                    Vec future = other.pos + other.velocity * std::min(5.0, travel * 10 / tank.speed);
                    if (segment_distance(tank.pos - other.pos, end - future) < 0.80) gain -= travel;
                }
            }
            for (Vec point : assigned)
                gain -= std::max(0.0, 1.3 - distance(end, point));
            for (const Tank& enemy : enemies)
                gain -= std::max(0.0, tank_incoming_risk(enemy, end, 5) -
                                       tank_incoming_risk(enemy, tank.pos, 5));
            if (gain > best_gain) { best_gain = gain; goal = end; }
        }
    }
    return best_gain > 0.10;
}

inline const Tank* Bot::approaching_guard(const Tank& tank) const {
    if (tank.role != "heavy" || !plan_tower_shot(tank.pos, true, false).impact) return nullptr;
    const Tank* nearest = nullptr;
    double best = 6.0;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "heavy") continue;
        const Vec offset = tank.pos - enemy.pos;
        const double gap = offset.length();
        if (gap >= best || !clear_shot(enemy.pos, tank.pos)) continue;
        if (gap > 2.5 && dot(enemy.velocity, offset.unit()) < 0.08) continue;
        nearest = &enemy;
        best = gap;
    }
    return nearest;
}

}  // namespace zcy
