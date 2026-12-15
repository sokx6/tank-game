#include "bot.hpp"

namespace zcy {

#include "data/replay_lanes.hpp"
#include "data/siege_openings.hpp"

bool Bot::enemy_blocks_path(const Tank& tank, Vec destination) const {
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

bool Bot::clear_wall_contact(const Tank& tank, Vec& goal) const {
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

const Tank* Bot::approaching_guard(const Tank& tank) const {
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

bool Bot::reposition_mortar(const Tank& tank, const Tank& pursuer, Vec& goal) const {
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

bool Bot::emergency_escape(const Tank& tank, Vec& goal) {
    const bool heavy = tank.role == "heavy";
    const double health_limit = heavy ? 80.0 : 40.0;
    if (tank.role == "scout" || tank.hp > health_limit) {
        committed_escape.erase(tank.id);
        return false;
    }

    const Tank* nearest = siege_pursuer(tank);
    if (!nearest || nearest->hp <= tank.hp) {
        committed_escape.erase(tank.id);
        return false;
    }
    const double threat_gap = distance(tank.pos, nearest->pos);
    const bool heavy_in_close_fire = heavy && threat_gap <= 4.2 &&
        clear_shot(nearest->pos, tank.pos);
    if (plan_tower_shot(tank.pos, heavy, true).impact && !heavy_in_close_fire) {
        committed_escape.erase(tank.id);
        return false;
    }
    const auto previous_stall = stalled_ticks.find(tank.id);
    const bool stalled = previous_stall != stalled_ticks.end() && previous_stall->second >= 4;
    auto previous_goal = committed_escape.find(tank.id);
    if (!stalled && previous_goal != committed_escape.end() &&
        previous_goal->second.first == nearest->id &&
        distance(tank.pos, previous_goal->second.second) > 0.55 &&
        free_point(previous_goal->second.second) &&
        clear_path(tank.pos, previous_goal->second.second)) {
        goal = previous_goal->second.second;
        return true;
    }
    committed_escape.erase(tank.id);

    const Vec tower = towers[1 - side].pos;
    const Vec predicted = nearest->pos + nearest->velocity * 4;
    const double current_gap = distance(tank.pos, predicted);
    const Vec attack_direction = (tower - tank.pos).unit();
    const double step_distance = heavy ? 2.1 : 2.8;
    double best_score = -INF;
    for (int i = 0; i < 16; ++i) {
        double angle = 2 * PI * i / 16;
        Vec candidate = tank.pos + Vec{std::cos(angle), std::sin(angle)} * step_distance;
        if (!free_point(candidate) || !clear_path(tank.pos, candidate)) continue;

        const double separation = distance(candidate, predicted);
        if (separation < std::min(current_gap, 2.0)) continue;
        const double attack_progress = dot(candidate - tank.pos, attack_direction);
        const bool sheltered = !clear_shot(predicted, candidate);
        double score = 2.1 * attack_progress +
            2.0 * std::min(3.0, separation) + (sheltered ? 3.0 : 0.0) -
            tank_incoming_risk(*nearest, candidate, 5);
        if (tank.role == "assault" && attack_progress < -0.25)
            score -= 5.0 + 1.5 * -attack_progress;
        if (plan_tower_shot(candidate, heavy, true).impact) score += 3.5;
        for (const std::vector<Tank>* group : {&allies, &enemies}) {
            for (const Tank& other : *group) {
                if (other.id == tank.id) continue;
                Vec future = other.pos + other.velocity * 4;
                double other_gap = distance(candidate, future);
                if (other_gap < 0.82) score -= (0.82 - other_gap) * 28;
                else if (other.side != side && other_gap < 2.5)
                    score -= (2.5 - other_gap) * 0.7;
                if (other.side == side && other_gap < 1.2)
                    score -= (1.2 - other_gap) * 5;
            }
        }
        if (score > best_score) {
            best_score = score;
            goal = candidate;
        }
    }
    if (best_score <= -INF) return false;
    committed_escape[tank.id] = {nearest->id, goal};
    return true;
}

Vec Bot::route(const Tank& tank, const Tank* threat, const std::vector<Vec>& assigned,
          std::vector<int>& gates, const Vec* approach_goal) const {
    gates.clear();
    bool defend = threat != nullptr;
    bool can_open = !defend && !covers.empty();
    auto bypass = bypass_until.find(tank.id);
    bool detour = bypass != bypass_until.end() && tick < bypass->second;
    std::vector<bool> usable(covers.size(), false);
    if (can_open && !detour) {
        for (size_t i = 0; i < covers.size(); ++i) {
            for (const Tank& ally : allies) {
                if (ally.role == "scout") continue;
                if (ally.id != tank.id && plan_tower_shot(ally.pos, ally.role == "heavy", true).impact) continue;
                Vec aim;
                if (tick < 42 || cover_aim(ally.pos, covers[i].rect, ally.role == "heavy", aim)) {
                    usable[i] = true;
                    break;
                }
            }
        }
    }
    const int count = width * height;
    const bool heavy = tank.role == "heavy";
    const bool in_tower_range = plan_tower_shot(tank.pos, heavy, true).impact > 0;
    const Tank* pursuer = tank.role == "assault" && !defend && !in_tower_range ? siege_pursuer(tank) : nullptr;
    const bool contested_route = (heavy || tank.role == "assault") && !defend && !in_tower_range &&
        std::any_of(enemies.begin(), enemies.end(), [&](const Tank& enemy) {
            return distance(tank.pos, enemy.pos) < 3.8;
        });
    const OpeningLane* opening = tank.role != "assault" && !defend && !detour && !contested_route && !approach_goal && !in_tower_range
        ? select_opening(tank) : nullptr;
    std::vector<double> dist(count, INF);
    std::vector<double> traffic(count, 0.0);
    std::vector<int> parent(count, -1);
    std::vector<char> open(count, false);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            open[y * width + x] = (can_open && cover_cells[y * width + x] >= 0 &&
                usable[cover_cells[y * width + x]]) ||
                free_point({x + 0.5, y + 0.5});
    Vec station{};
    if (opening) {
        Vec points[4];
        for (int i = 0; i < 4; ++i) points[i] = map_lane_point(opening->points[i]);
        station = points[3];
        for (int id = 0; id < count; ++id) {
            if (!open[id]) continue;
            Vec p{id % width + 0.5, id / width + 0.5};
            double gap = INF;
            for (int i = 1; i < 4; ++i)
                gap = std::min(gap, segment_distance(points[i-1] - p, points[i] - p));
            traffic[id] = 0.36 * clamp(gap - 1.2, 0, 4);
        }
    }
    // Price occupied passages on the whole route so a vehicle can change lanes before contact.
    for (const auto* group : {&allies, &enemies}) {
        for (const Tank& other : *group) {
            if (other.id == tank.id || distance(tank.pos, other.pos) > 10) continue;
            double ahead_ticks = clamp(distance(tank.pos, other.pos) * 10 / tank.speed, 0, 9);
            Vec future = other.pos + other.velocity * ahead_ticks;
            int x0 = std::max(0, int(std::floor(std::min(other.pos.x, future.x) - 2)));
            int y0 = std::max(0, int(std::floor(std::min(other.pos.y, future.y) - 2)));
            int x1 = std::min(width - 1, int(std::ceil(std::max(other.pos.x, future.x) + 2)));
            int y1 = std::min(height - 1, int(std::ceil(std::max(other.pos.y, future.y) + 2)));
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    Vec p{x + 0.5, y + 0.5};
                    double gap = segment_distance(other.pos - p, future - p);
                    if (gap < 1.65) traffic[y * width + x] += (1.65 - gap) * 3.0;
                    if (contested_route && other.side != side && gap < 1.3)
                        traffic[y * width + x] += (1.3 - gap) * 10.0;
                }
            }
        }
    }
    bool exposed_approach = false;
    if ((heavy || contested_route) && !defend) {
        // Count exposed cells along the approach, not only the final mortar station.
        for (const Tank& enemy : enemies)
            exposed_approach |= tank_incoming_risk(enemy, tank.pos, 5) > 1.0;
        for (int id = 0; id < count; ++id) {
            if (!open[id]) continue;
            Vec point{id % width + 0.5, id / width + 0.5};
            double travel = distance(tank.pos, point);
            if (travel > 8) continue;
            int arrival = int(std::ceil(travel * 10 / tank.speed));
            for (const Tank& enemy : enemies)
                traffic[id] += tank_incoming_risk(enemy, point, arrival) / (1 + 0.11 * arrival);
            if (pursuer && pursuer->role != "heavy" && pursuer->reload <= arrival + 4)
                traffic[id] += 0.8 * pursuit_exposure(*pursuer, point, arrival);
        }
    }
    if (heavy && detour && !defend && !in_tower_range) {
        const Vec stalled_at = bypass_point.at(tank.id);
        for (int id = 0; id < count; ++id) {
            if (!open[id]) continue;
            const Vec point{id % width + 0.5, id / width + 0.5};
            const double gap = distance(point, stalled_at);
            if (gap < 2.4 && distance(point, tank.pos) > 0.5)
                traffic[id] += 2.0 * (2.4 - gap);
        }
    }
    int sx = std::max(0, std::min(width - 1, int(tank.pos.x)));
    int sy = std::max(0, std::min(height - 1, int(tank.pos.y)));
    using Entry = std::pair<double, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    for (int y = std::max(0, sy - 1); y <= std::min(height - 1, sy + 1); ++y) {
        for (int x = std::max(0, sx - 1); x <= std::min(width - 1, sx + 1); ++x) {
            int id = y * width + x;
            Vec point{x + 0.5, y + 0.5};
            if (!open[id] || !clear_path(tank.pos, point) ||
                (contested_route && enemy_blocks_path(tank, point))) continue;
            dist[id] = distance(tank.pos, point);
            queue.push({dist[id], id});
        }
    }
    if (queue.empty()) return tank.pos;
    const int dx[] = {1, 1, 0, -1, -1, -1, 0, 1};
    const int dy[] = {0, 1, 1, 1, 0, -1, -1, -1};
    while (!queue.empty()) {
        auto [cost, id] = queue.top();
        queue.pop();
        if (cost > dist[id] + 1e-6) continue;
        int x = id % width, y = id / width;
        for (int i = 0; i < 8; ++i) {
            int nx = x + dx[i], ny = y + dy[i];
            if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;
            int next = ny * width + nx;
            if (!open[next] || (dx[i] && dy[i] && (!open[y * width + nx] || !open[ny * width + x]))) continue;
            double next_cost = cost + (dx[i] && dy[i] ? 1.4142 : 1.0);
            next_cost += traffic[next];
            if (can_open && cover_cells[next] >= 0 && cover_cells[next] != cover_cells[id])
                next_cost += 1.8;
            if (next_cost < dist[next]) {
                dist[next] = next_cost;
                parent[next] = id;
                queue.push({next_cost, next});
            }
        }
    }
    Vec target = approach_goal ? *approach_goal : defend ? threat->pos : towers[1 - side].pos;
    double best_score = INF;
    double fallback_score = INF;
    int best = -1;
    int fallback = -1;
    for (int id = 0; id < count; ++id) {
        if (!open[id] || dist[id] >= INF) continue;
        if (can_open && cover_cells[id] >= 0) continue;
        Vec point{id % width + 0.5, id / width + 0.5};
        double gap = distance(point, target);
        if (approach_goal) {
            // Prefer a connected cell from which the original trajectory can resume.
            double value = dist[id] + 5.0 * gap;
            if (gap < 1.5 && clear_path(point, target)) {
                if (value < best_score) { best_score = value; best = id; }
            } else if (value < fallback_score) { fallback_score = value; fallback = id; }
            continue;
        }
        TowerShot siege = !defend ? plan_tower_shot(point, heavy, detour || tank.role == "assault") : TowerShot{};
        bool firing_position = defend
            ? gap >= (heavy ? 1.2 : 1.9) && gap <= (heavy ? 8.7 : 11.4) &&
              (heavy || clear_shot(point, target))
            : gap <= (heavy ? 10.0 : 13.55) && siege.impact > 0;
        double fallback_value = dist[id] + 2.4 * gap;
        if (fallback_value < fallback_score) { fallback_score = fallback_value; fallback = id; }
        if (!firing_position) continue;
        double score = dist[id] + gap * (tank.role == "heavy" ? 0.08 : 0.03);
        if (!defend && tank.role == "assault") score += siege.impact * tank.speed / 10;
        if (opening) score += std::min(8.0, distance(point, station) * 0.95);
        if (detour) score += 2.0 * std::max(0.0, 3.0 - distance(point, bypass_point.at(tank.id)));
        if (!defend) {
            if (gap <= 9.0) score += 1.5 * towers[1 - side].locks;
            if (heavy) score += 2.0 * std::max(0.0, gap - 9.5);
            // Compare firing lanes by whether a visible opponent can actually hit this cell.
            if (tank.role != "scout" && score < best_score) {
                for (const Tank& enemy : enemies) {
                    Vec offset = point - enemy.pos;
                    double separation = offset.length();
                    if (enemy.role == "heavy") {
                        if (separation < 10.8) score += std::min(2.0, 10.8 - separation);
                        continue;
                    }
                    if (separation > 12.92 || !clear_shot(enemy.pos, point)) continue;
                    double bearing = std::atan2(offset.y, offset.x);
                    double turn = std::abs(angle_difference(bearing, enemy.turret));
                    double exposure = (enemy.role == "assault" ? 2.4 : 1.6) +
                        2.0 * std::max(0.0, 1.0 - turn / (PI / 3));
                    score += exposure * (tank.hp <= 48 ? 1.5 : 1.0);
                }
            }
        }
        if (ZCY_TEAM_STRATEGY) {
            for (Vec other : assigned) score += std::max(0.0, 3.2 - distance(point, other)) * 5.0;
            for (const Tank& enemy : enemies) {
                double separation = distance(point, enemy.pos);
                if (tank.role == "heavy" && separation < 4) score += (4 - separation) * 0.8;
            }
        }
        if (score < best_score) { best_score = score; best = id; }
    }
    if (best_score >= INF) best = fallback;
    if (best < 0) return tank.pos;
    std::vector<int> path;
    for (int at = best; at >= 0; at = parent[at]) path.push_back(at);
    std::reverse(path.begin(), path.end());
    if (can_open) {
        for (int id : path) {
            int gate = cover_cells[id];
            if (gate >= 0 && std::find(gates.begin(), gates.end(), gate) == gates.end())
                gates.push_back(gate);
        }
    }
    Vec waypoint = tank.pos;
    for (int id : path) {
        Vec candidate{id % width + 0.5, id / width + 0.5};
        if (distance(tank.pos, candidate) > (exposed_approach ? 1.9 : 3.0) ||
            !clear_path(tank.pos, candidate) ||
            (contested_route && enemy_blocks_path(tank, candidate))) break;
        waypoint = candidate;
    }
    if (!defend && !approach_goal && heavy && best_score < INF) {
        Vec cell{best % width + 0.5, best / width + 0.5};
        if (distance(waypoint, cell) < 0.01) {
            Vec station = mortar_station(tank, cell, assigned);
            if (clear_path(tank.pos, station)) waypoint = station;
        }
    }
    return waypoint;
}

bool Bot::boost_for_move(const Tank& tank, Vec waypoint, const Tank* threat) const {
    if (distance(tank.pos, waypoint) <= 2.0) return false;
    const Tower& tower = towers[1 - side];
    if (!threat && tank.role != "heavy" && !tower.locks && tower.shield &&
        tank.reload <= tower.shield && plan_tower_shot(tank.pos, false, true).impact)
        return false;
    const bool wait_for_last_lock = tank.role != "heavy" && tower.locks == 1 &&
        (tower.shield || tower.hp <= 107) && !threat &&
        plan_tower_shot(tank.pos, false, true).impact &&
        std::none_of(enemies.begin(), enemies.end(), [&](const Tank& enemy) {
            return distance(tank.pos, enemy.pos) < 4.0;
        });
    return !wait_for_last_lock;
}

std::vector<PredictedShot> Bot::predict_close_shots(const Tank& tank) const {
    std::vector<PredictedShot> result;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "heavy" || distance(enemy.pos, tank.pos) > 4.6 ||
            !clear_shot(enemy.pos, tank.pos)) continue;
        // A missing enemy reload is possible under shared vision. In that
        // case consider an immediate shot, but use it only as a soft cost.
        const int ready = enemy.reload_known ? std::max(1, enemy.reload) : 1;
        if (ready > 3) continue;
        int launch = ready;
        Vec origin = enemy.pos;
        Vec target = tank.pos;
        for (int pass = 0; pass < 3; ++pass) {
            const Vec predicted_origin = enemy.pos + enemy.velocity * launch;
            origin = clear_path(enemy.pos, predicted_origin) ? predicted_origin : enemy.pos;
            const int flight = std::max(0, int(std::ceil((distance(origin, target) - 0.5) / 1.2)) - 1);
            const Vec predicted_target = tank.pos + tank.velocity * std::min(launch + flight, 5);
            target = clear_path(tank.pos, predicted_target) ? predicted_target : tank.pos;
            const Vec line = target - origin;
            if (line.length() < 0.5) break;
            const double aim = std::atan2(line.y, line.x);
            const int turn = int(std::ceil(std::abs(angle_difference(aim, enemy.turret)) / (PI / 5)));
            launch = std::max(ready, turn);
        }
        const Vec line = target - origin;
        if (line.length() < 0.5 || launch > 3 || !clear_shot(origin, target)) continue;
        const Vec direction = line.unit();
        result.push_back({origin + direction * 0.5, direction, launch,
                          enemy.role == "assault" ? 24.0 : 16.0});
    }
    return result;
}

bool Bot::predicted_shot_hits(const PredictedShot& shot, Vec position, int step) const {
    if (step < shot.launch) return false;
    const Vec before = shot.origin + shot.dir * (1.2 * (step - shot.launch));
    const Vec after = before + shot.dir * 1.2;
    return segment_distance(position - before, position - after) <= 0.48 &&
        clear_shot(shot.origin, position) && !resource_blocks(shot.origin, position);
}

Vec Bot::movement(const Tank& tank, Vec waypoint, bool boost, const Tank* pursuer,
             const Tank* screened, const Tank* close_target) const {
    double remaining = distance(tank.pos, waypoint);
    Vec desired = (waypoint - tank.pos).unit();
    const double tower_distance = distance(tank.pos, towers[1-side].pos);
    const bool mortar_run = tank.role == "heavy" && towers[1-side].locks == 3 &&
        tank.hp > 48 && tower_distance > 11.5 && tower_distance <= 17.25 &&
        plan_tower_shot(waypoint, true, false).impact && clear_path(tank.pos, waypoint);
    const bool opening_run = tick < 115 && tank.role == "assault" && tank.hp > 48 &&
        !plan_tower_shot(tank.pos, false, false).impact;
    if (remaining > 0.5) {
        const Tank* blocker = nullptr;
        double nearest = INF;
        for (const std::vector<Tank>* group : {&allies, &enemies}) {
            for (const Tank& other : *group) {
                if (other.id == tank.id) continue;
                Vec offset = other.pos - tank.pos;
                // A parallel teammate moving out of the way does not block the lane.
                if (opening_run && other.side == side && dot(other.velocity, desired) > 0.12 &&
                    segment_distance(offset, offset + other.velocity * 5.0 - desired * 1.25) >= 0.8) continue;
                double ahead = dot(offset, desired);
                double lateral = std::abs(offset.x * desired.y - offset.y * desired.x);
                if (ahead > 0 && ahead < std::min(2.4, remaining + 0.5) && lateral < 0.95 && ahead < nearest) {
                    nearest = ahead;
                    blocker = &other;
                }
            }
        }
        if (blocker) {
            Vec across{-desired.y, desired.x};
            Vec route_direction = desired;
            double best_detour = -INF;
            for (double sign : {1.0, -1.0}) {
                for (double forward : {0.8, 0.0}) {
                    Vec option = tank.pos + across * (1.15 * sign) + route_direction * forward;
                    if (!clear_path(tank.pos, option)) continue;
                    Vec future = blocker->pos + blocker->velocity * 3.0;
                    double clearance = segment_distance(tank.pos - blocker->pos, option - future);
                    double score = forward + 2.5 * std::min(clearance, 1.1);
                    if (score > best_detour) { best_detour = score; waypoint = option; }
                }
            }
            remaining = distance(tank.pos, waypoint);
            desired = (waypoint - tank.pos).unit();
        }
    }
    const double first_speed = next_move_speed(tank, boost);
    double approach = std::min(1.0, remaining / (first_speed * 0.1));
    Vec best = desired;
    double best_score = -INF;
    struct DriveOption {
        Vec direction;
        double damage, score;
        bool turns_back, clears_stall;
    };
    std::vector<DriveOption> options;
    double lowest_damage = INF;
    const int ready_step = tank.burst > 0 ? tank.burst : std::max(1, tank.reload);
    const bool siege = tank.role == "assault" || tank.role == "heavy";
    const bool account_for_impacts = siege || close_target;
    const auto stall = stalled_ticks.find(tank.id);
    const int stalled = stall == stalled_ticks.end() ? 0 : stall->second;
    const bool stuck_on_approach = tank.role == "heavy" && stalled >= 7 && remaining > 0.12 &&
        !plan_tower_shot(tank.pos, true, false).impact;
    const bool pressure_lane = tank.role == "assault" && ready_step <= 7 &&
        tower_distance < 16.4 && !enemies.empty();
    int mortar_horizon = 0;
    if (account_for_impacts) {
        // A mortar can land ten frames after its warning first appears.
        // Account for the full warning while there is still room to turn.
        for (const Artillery& shell : artillery) {
            if (shell.ticks >= 1 && shell.ticks <= 10 &&
                distance(tank.pos, shell.pos) <= 2.5 + 0.37 * shell.ticks)
                mortar_horizon = std::max(mortar_horizon, shell.ticks);
        }
    }
    const int horizon = std::max(7, mortar_horizon);
    const bool running_lane = siege && opening_plan.count(tank.id) && tank.hp > 48;
    const Vec forward_lane = (waypoint - tank.pos).unit();
    const bool under_barrage = tank.role == "assault" && mortar_horizon > 0;
    const double incoming_weight = tank.shield_hp >= 24 ? 0.20 : 1.0;
    auto rush = race_push_until.find(tank.id);
    const bool entering_grass = tank.role == "scout" && last_grass_probe == tick;
    bool pushing = opening_run || mortar_run || entering_grass ||
        (rush != race_push_until.end() && tick < rush->second && tank.hp > 32);
    const int pursuer_ready = pursuer ? std::max(2, pursuer->reload) : 0;
    const double pursuit_weight = pursuer && tank.hp <= (pursuer->role == "assault" ? 48.0 : 16.0)
        ? 3.5 : 2.0;
    std::vector<Vec> candidates{desired, {0, 0}};
    const std::vector<PredictedShot> close_shots = predict_close_shots(tank);
    for (int i = 0; i < 16; ++i) {
        double angle = 2 * PI * i / 16;
        candidates.push_back({std::cos(angle), std::sin(angle)});
    }
    if (close_target) {
        const Vec contact = (close_target->pos - tank.pos).unit();
        const Vec lateral{-contact.y, contact.x};
        candidates.push_back(lateral);
        candidates.push_back(lateral * -1.0);
    }
    for (Vec candidate : candidates) {
        Vec pos = tank.pos;
        double heading = tank.heading;
        double risk = 0;
        std::vector<double> mortar_damage_by_shell(artillery.size(), 0.0);
        std::vector<bool> direct_hits(account_for_impacts ? shots.size() : 0, false);
        std::vector<bool> predicted_hits(close_shots.size(), false);
        double direct_damage = 0;
        bool tower_window = false;
        bool turns_back = false;
        bool following_route = distance(candidate, desired) < 1e-6;
        bool reached_waypoint = false;
        double combat_strafe = 0;
        double screen_value = 0;
        double reply_value = 0;
        for (int step = 1; step <= horizon; ++step) {
            Vec previous = pos;
            if (candidate.length() > 0.01 && !reached_waypoint) {
                double speed = std::max(2.5, first_speed - 0.05625 * (step - 1));
                const Vec delta = drive_step(candidate * (following_route ? approach : 1.0),
                                             heading, speed);
                Vec next = drive_position(pos, delta);
                if (following_route && distance(pos, waypoint) <= distance(pos, next)) {
                    if (distance(pos, waypoint) <= 0.1 * speed && clear_path(pos, waypoint)) next = waypoint;
                    reached_waypoint = true;
                }
                bool blocked = delta.length() > 0.01 && distance(next, pos) < 0.01;
                for (const std::vector<Tank>* group : {&allies, &enemies}) {
                    for (const Tank& other : *group) {
                        if (other.id == tank.id) continue;
                        Vec other_before = other.pos + other.velocity * (step - 1);
                        Vec other_after = other.pos + other.velocity * step;
                        double before = distance(pos, other_before);
                        double after = distance(next, other_after);
                        double closest = segment_distance(pos - other_before, next - other_after);
                        if (closest < 0.755 && after < before + 0.001) blocked = true;
                    }
                }
                if (blocked) risk += 5;
                else pos = next;
            }
            if (under_barrage && step == 1) {
                for (const Artillery& shell : artillery) {
                    if (shell.ticks < 1 || shell.ticks > 5) continue;
                    const double start_gap = distance(tank.pos, shell.pos);
                    if (start_gap <= 2.5 && distance(pos, shell.pos) + 0.02 < start_gap)
                        turns_back = true;
                }
            }
            if ((under_barrage || pressure_lane) && step == ready_step) {
                const TowerShot lane = plan_tower_shot(pos, false, true, step, true);
                tower_window = lane.impact && ready_step - 1 + lane.impact >= towers[1 - side].shield;
            }
            if (close_target && step == ready_step && !tower_window) {
                Vec intercept = close_target->pos + close_target->velocity * step;
                if (free_point(intercept) && clear_path(close_target->pos, intercept)) {
                    const double flight = std::max(0.0, std::ceil((distance(pos, intercept) - 0.92) / 1.2) - 1);
                    const Vec lead = intercept + close_target->velocity * flight;
                    if (free_point(lead) && clear_path(intercept, lead)) intercept = lead;
                    const Vec offset = intercept - pos;
                    const double range = offset.length();
                    const double aim = std::atan2(offset.y, offset.x);
                    const double turn = std::ceil(std::abs(angle_difference(aim, tank.turret)) / (PI / 5));
                    if (range >= 0.76 && range <= 4.4 && turn <= step && clear_shot(pos, intercept) &&
                        !resource_blocks(pos, intercept - offset.unit() * 0.42, 0.02)) {
                        const bool first = close_target->reload_known && close_target->reload > step + flight;
                        reply_value = (first ? 3.5 : 1.5) / (1.0 + flight);
                    }
                }
            }
            for (size_t i = 0; i < shots.size(); ++i) {
                const Shot& shot = shots[i];
                Vec bullet = shot.pos + shot.dir * (step * 1.2);
                Vec bullet_before = bullet - shot.dir * 1.2;
                double gap = segment_distance(previous - bullet_before, pos - bullet);
                // The replay shot tuple omits the role. Count each projectile
                // once at the lower of the two direct damage values.
                if (account_for_impacts && !direct_hits[i] &&
                    segment_distance(pos - bullet_before, pos - bullet) <= 0.42 &&
                    clear_shot(shot.pos, pos) && !resource_blocks(shot.pos, pos)) {
                    direct_hits[i] = true;
                    direct_damage += 16;
                }
                if (gap < 0.78 && clear_shot(shot.pos, bullet))
                    risk += incoming_weight * (0.78 - gap) * 16;
            }
            // A possible shot is less certain than a projectile already in
            // flight. Penalize exposure without applying a hard damage veto.
            for (size_t i = 0; i < close_shots.size(); ++i) {
                if (!predicted_hits[i] && predicted_shot_hits(close_shots[i], pos, step)) {
                    predicted_hits[i] = true;
                    risk += incoming_weight * 0.55 * close_shots[i].damage;
                }
            }
            for (const Tank& enemy : enemies) {
                if (enemy.role == "heavy") continue;
                Vec origin = enemy.pos + enemy.velocity * step;
                Vec gun{std::cos(enemy.turret), std::sin(enemy.turret)};
                Vec offset = pos - origin;
                double along = dot(offset, gun);
                double across = std::abs(offset.x * gun.y - offset.y * gun.x);
                double launch_tick = step - std::max(0.0, along - 0.5) / 1.2;
                if (launch_tick >= std::max(0, enemy.reload - 1) && along > 0.3 &&
                    along < 12.8 && across < 0.9 && clear_shot(origin, pos))
                    risk += incoming_weight * (pushing ? 0.28 : 1.0) * (0.9 - across) *
                            (enemy.role == "assault" ? 2.0 : 1.5);

                double initial_gap = distance(tank.pos, enemy.pos);
                if (initial_gap < 8.0 && initial_gap > 0.78) {
                    Vec relative = previous - (enemy.pos + enemy.velocity * (step - 1));
                    Vec movement_step = pos - previous;
                    double tangent = std::abs(relative.unit().x * movement_step.y -
                                              relative.unit().y * movement_step.x);
                    double engagement = clamp((8.0 - initial_gap) / 6.0, 0.0, 1.0);
                    combat_strafe += tangent * engagement;
                }
            }
            if (screened) {
                const Vec runner = screened->pos + screened->velocity * std::min(step, 5);
                const Vec home = towers[side].pos - runner;
                const Vec toward = home.unit();
                const Vec relative = pos - runner;
                const double ahead = dot(toward, relative);
                const double offset = std::abs(toward.x * relative.y - toward.y * relative.x);
                if (ahead > 0.5 && ahead < std::min(home.length() - 1.35, 4.0)) {
                    const double margin = 0.42 - offset - 1.35 * ahead / home.length();
                    const bool due = screened->reload <= step + 1 &&
                        towers[side].shield <= step + 10;
                    screen_value += (due ? 1.1 : 0.35) * clamp(0.55 + 2.0 * margin, 0.0, 1.0);
                }
            }
            if (pursuer && step == pursuer_ready)
                risk += pursuit_weight * pursuit_exposure(*pursuer, pos, step);
            for (size_t index = 0; index < artillery.size(); ++index) {
                const Artillery& shell = artillery[index];
                const int tolerance = account_for_impacts ? 0 : 1;
                if (std::abs(shell.ticks - step) > tolerance) continue;
                double gap = distance(pos, shell.pos);
                double blast_damage = mortar_damage_at(gap);
                if (blast_damage <= 0) continue;
                // The assault spends its shield once across simultaneous impacts.
                if (!account_for_impacts) blast_damage = std::max(0.0, blast_damage - tank.shield_hp);
                mortar_damage_by_shell[index] = std::max(mortar_damage_by_shell[index], blast_damage);
                for (const Tank& ally : allies) {
                    if (ally.id == tank.id) continue;
                    Vec ally_future = ally.pos + ally.velocity * step;
                    if (mortar_damage_at(distance(ally_future, shell.pos)) <= 0) continue;
                    double separation = distance(pos, ally_future);
                    risk += std::max(0.0, 3.2 - separation) * 5.0;
                }
            }
            for (const Tank& ally : allies) {
                if (ally.id == tank.id) continue;
                const Vec future = ally.pos + ally.velocity * step;
                risk += std::max(0.0, 1.0 - distance(pos, future)) * 2;
                if (tick < 65 && tank.role == "scout" && ally.role == "assault" &&
                    dot(pos - ally.pos, ally.velocity) > 0)
                    risk += 4.0 * std::max(0.0, 1.35 - distance(pos, future));
            }
        }
        double mortar_damage = 0;
        for (double damage : mortar_damage_by_shell) mortar_damage += damage;
        const double impact_damage = account_for_impacts ?
            std::max(0.0, mortar_damage + direct_damage - tank.shield_hp) : mortar_damage;
        risk += 0.18 * impact_damage;
        double progress = distance(tank.pos, waypoint) - distance(pos, waypoint);
        double score = (pushing ? 5.0 : 2.5) * progress - risk;
        if (running_lane && remaining > 0.65) {
            const double forward_progress = dot(pos - tank.pos, forward_lane);
            if (forward_progress < -0.2) turns_back = true;
            score += 2.0 * std::min(remaining, forward_progress);
        }
        score += (screened ? screen_value : 1.8 * combat_strafe) + reply_value;
        if (entering_grass && distance(pos, waypoint) < 0.17) score += 4.0;
        if (mortar_run && plan_tower_shot(pos, true, false).impact) score += 4.0;
        if (opening_run) {
            const Vec tower = towers[1 - side].pos;
            score += 2.0 * (distance(tank.pos, tower) - distance(pos, tower));
            if (plan_tower_shot(pos, false, true).impact) score += 3.0;
        }
        if (remaining > 0.65 && stalled >= 4)
            score += std::min(4.0, 0.75 * (stalled - 3)) * distance(pos, tank.pos);
        if (tower_window) score += 3.0;
        lowest_damage = std::min(lowest_damage, impact_damage);
        const bool clears_stall = stuck_on_approach && distance(pos, tank.pos) > 0.20 &&
            (progress > 0.10 || plan_tower_shot(pos, true, false).impact);
        options.push_back({candidate, impact_damage, score, turns_back, clears_stall});
    }
    // Compare every path to the same minimum. A sequence of slightly worse
    // candidates must not drift back into the blast as route scores rise.
    const bool protect_sieger = mortar_horizon > 0 || (account_for_impacts && !shots.empty());
    const double slack = lowest_damage >= tank.hp ? 1.0 : (protect_sieger ? 3.0 : INF);
    // Resolve stalls only among routes with comparable projected damage.
    const bool can_clear_stall = std::any_of(options.begin(), options.end(), [&](const DriveOption& option) {
        return option.clears_stall && !option.turns_back && option.damage <= lowest_damage + 1.0 &&
            (lowest_damage >= tank.hp || option.damage < tank.hp);
    });
    bool best_turns_back = true;
    for (const DriveOption& option : options) {
        if (can_clear_stall && (!option.clears_stall || option.damage > lowest_damage + 1.0)) continue;
        if (lowest_damage < tank.hp && option.damage >= tank.hp) continue;
        if (option.damage > lowest_damage + slack) continue;
        if (option.turns_back && !best_turns_back) continue;
        if ((best_turns_back && !option.turns_back) || option.score > best_score) {
            best_turns_back = option.turns_back;
            best_score = option.score;
            best = option.direction;
        }
    }
    return distance(best, desired) < 1e-6 ? best * approach : best;
}

Vec Bot::drive_step(Vec command, double& heading, double speed) {
    if (command.length() < 1e-8) return {};
    double direction = std::atan2(command.y, command.x);
    double turn = angle_difference(direction, heading);
    if (std::abs(turn) > PI / 2) turn = angle_difference(direction + PI, heading);
    heading += clamp(turn, -PI / 10, PI / 10);
    if (std::abs(turn) > PI / 4) return {};
    double forward = std::min(1.0, command.length()) * std::cos(direction - heading);
    return Vec{std::cos(heading), std::sin(heading)} * (0.1 * speed * forward);
}

bool Bot::cover_aim(Vec origin, const Rect& rect, bool heavy, Vec& aim) const {
    aim = {clamp(origin.x, rect.x + 0.24, rect.x + rect.w - 0.24),
           clamp(origin.y, rect.y + 0.24, rect.y + rect.h - 0.24)};
    double gap = distance(origin, aim);
    if (heavy) {
        if (gap >= 1.0) return gap <= 9.0;
        // At a gate the near edge may be inside minimum range while its
        // interior is still reachable by a mortar at a legal distance.
        const Vec center{rect.x + rect.w * 0.5, rect.y + rect.h * 0.5};
        const Vec far{origin.x <= center.x ? rect.x + rect.w - 0.08 : rect.x + 0.08,
                      origin.y <= center.y ? rect.y + rect.h - 0.08 : rect.y + 0.08};
        constexpr double minimum = 1.015;
        if (distance(origin, far) < minimum) return false;
        const Vec offset = aim - origin;
        const Vec through_cover = far - aim;
        const double squared = dot(through_cover, through_cover);
        const double projection = dot(offset, through_cover);
        const double needed = minimum * minimum - dot(offset, offset);
        const double fraction = (std::sqrt(projection * projection + squared * needed) - projection) / squared;
        aim = aim + through_cover * fraction;
        return true;
    }
    if (gap > 12.5) return false;
    for (const Rect& wall : walls) {
        if (wall.x == rect.x && wall.y == rect.y && wall.w == rect.w && wall.h == rect.h) continue;
        if (segment_intersects(origin, aim, wall)) return false;
    }
    return true;
}

const Cover* Bot::opening_shot(const Tank& tank, Vec origin, Vec& target) const {
    if (covers.empty() || tank.role == "scout") return nullptr;
    bool heavy = tank.role == "heavy";
    const Cover* result = nullptr;
    double maximum = -INF;
    for (size_t i = 0; i < covers.size(); ++i) {
        const Cover& cover = covers[i];
        double demand = 0;
        for (const Tank& ally : allies) {
            auto plan = route_covers.find(ally.id);
            if (plan == route_covers.end()) continue;
            auto found = std::find(plan->second.begin(), plan->second.end(), int(i));
            if (found != plan->second.end()) demand += found == plan->second.begin() ? 2.0 : 1.0;
        }
        Vec aim;
        if (demand == 0 || !cover_aim(origin, cover.rect, heavy, aim)) continue;
        double score = 2.0 * demand - distance(origin, aim) * 0.1;
        // The assault can take the near panel while the heavy shoots over it at the far panel.
        if (heavy) {
            for (const Tank& ally : allies) {
                Vec direct;
                if (ally.role == "assault" && ally.reload <= 8 &&
                    (ally.skill_ready || cover.hp <= 24) && cover_aim(ally.pos, cover.rect, false, direct))
                    score -= 12;
            }
        }
        if (score > maximum) { maximum = score; result = &cover; target = aim; }
    }
    return result;
}

// If a legal step repeatedly makes no progress just outside grass,
// use the last visible contact to bound the possible blocking positions.
void Bot::check_hidden_blocker(const Tank& tank) {
    if (tank.role != "assault" || grass.empty() || assault_intent.tick != tick - 1 ||
        distance(assault_intent.start, tank.pos) > 0.02 ||
        distance(assault_intent.start, assault_intent.end) < 0.12) return;
    for (const auto* group : {&allies, &enemies}) {
        for (const auto& other : *group) {
            if (other.id != tank.id && distance(assault_intent.end, other.pos) < 1.05) return;
        }
    }
    const Vec directed = (assault_intent.end - tank.pos).unit();
    double best = INF;
    for (const auto& enemy : last_seen_enemy) {
        const History& seen = enemy.second;
        if (seen.tick >= tick || tick - seen.tick > 24 ||
            distance(seen.pos, tank.pos) > 2.0) continue;
        for (const Rect& patch : grass) {
            Vec estimate = tank.pos + directed * 0.86;
            estimate.x = clamp(estimate.x, patch.x + 0.01, patch.x + patch.w - 0.01);
            estimate.y = clamp(estimate.y, patch.y + 0.01, patch.y + patch.h - 0.01);
            const double error = distance(estimate, seen.pos);
            if (error > std::min(1.6, (tick - seen.tick) * 0.37) ||
                distance(estimate, assault_intent.end) > 0.77 || distance(estimate, tank.pos) < 0.74 ||
                !free_point(estimate) || !clear_shot(tank.pos, estimate) || error >= best) continue;
            best = error;
            hidden_contact = estimate;
            last_hidden_contact = tick;
        }
    }
}

bool Bot::assault_escape_blocker(const Tank& tank, Vec& escape_goal) const {
    if (tank.role != "assault") return false;

    const Vec toward_tower = (towers[1 - side].pos - tank.pos).unit();
    const Vec across{-toward_tower.y, toward_tower.x};
    const Tank* blocker = nullptr;
    double closest = INF;
    for (const Tank& enemy : enemies) {
        const double gap = distance(tank.pos, enemy.pos);
        const bool mortar_contact = enemy.role == "heavy" && gap <= 2.4;
        if (gap > 2.15 || (!mortar_contact && !clear_shot(enemy.pos, tank.pos))) continue;
        if (gap < closest) {
            closest = gap;
            blocker = &enemy;
        }
    }
    if (!blocker) return false;

    const Vec predicted_blocker = blocker->pos + blocker->velocity * 1.5;
    Vec away = (tank.pos - predicted_blocker).unit();
    if (away.length() < 1e-6) away = across;
    const std::array<Vec, 5> directions{{
        away,
        (away + across).unit(),
        (away - across).unit(),
        (away + across * 1.6).unit(),
        (away - across * 1.6).unit()
    }};
    const Vec tower = towers[1 - side].pos;
    double best = INF;
    for (Vec direction : directions) {
        if (dot(direction, away) < 0.2) continue;
        const Vec point = tank.pos + direction * 1.55;
        if (!free_point(point, 0.42) || !clear_path(tank.pos, point) ||
            distance(point, predicted_blocker) < 1.35) continue;

        bool occupied = false;
        for (const Tank& ally : allies) {
            if (ally.id != tank.id && distance(point, ally.pos + ally.velocity * 1.5) < 1.05) {
                occupied = true;
                break;
            }
        }
        if (occupied) continue;
        for (const Tank& enemy : enemies) {
            if (enemy.id != blocker->id &&
                distance(point, enemy.pos + enemy.velocity * 1.5) < 1.05) {
                occupied = true;
                break;
            }
        }
        if (occupied) continue;

        const double progress = distance(tank.pos, tower) - distance(point, tower);
        const double clearance = distance(point, predicted_blocker);
        const double cost = distance(tank.pos, point) - 0.8 * progress -
            0.25 * std::min(clearance, 2.5);
        if (cost < best) {
            best = cost;
            escape_goal = point;
        }
    }
    return best < INF;
}

// Follow the demonstrated turn and throttle while the next segment is free.
// A nearby blocker or an incoming hit hands steering back to the combat planner.
bool Bot::opening_drive(const Tank& tank, const SiegeOpening& plan, bool& boost,
                   double& turn, double& throttle, Vec& origin) const {
    if (tick + 1 >= plan.count || distance(tank.pos, map_lane_point(plan.points[tick])) > 0.62)
        return false;
    const Vec desired = map_lane_point(plan.points[tick + 1]) - tank.pos;
    if (desired.length() < 0.04) return false;
    double angle = angle_difference(std::atan2(desired.y, desired.x), tank.heading);
    if (std::abs(angle) > PI / 2) angle = angle_difference(angle, PI);
    turn = clamp(angle / (PI / 10), -1, 1);
    const double heading = tank.heading + turn * (PI / 10);
    const Vec forward{std::cos(heading), std::sin(heading)};
    const bool accelerate = plan.boost > 0 && tick + 1 >= plan.boost;
    const double step = 0.1 * next_move_speed(tank, accelerate);
    throttle = clamp(dot(desired, forward) / step, -1.0, 1.0);
    const Vec next = tank.pos + forward * (throttle * step);
    if (!clear_path(tank.pos, next)) return false;
    for (const auto* group : {&allies, &enemies}) {
        for (const Tank& other : *group) {
            if (other.id != tank.id && segment_distance(tank.pos - other.pos,
                    next - other.pos - other.velocity) < 0.79) return false;
        }
    }
    for (const Shot& shot : shots) {
        for (int t = 1; t <= 5 && tick + t < plan.count; ++t) {
            const Vec pos = map_lane_point(plan.points[tick + t]);
            const Vec from = shot.pos + shot.dir * (1.2 * (t - 1));
            if (segment_distance(pos - from, pos - from - shot.dir * 1.2) < 0.55 &&
                clear_shot(shot.pos, pos)) return false;
        }
    }
    // Do not continue a recorded opening through a visible close-range gun
    // when the recorded trajectory intersects its predicted next shot.
    for (const PredictedShot& shot : predict_close_shots(tank)) {
        for (int t = 1; t <= 5 && tick + t < plan.count; ++t) {
            const Vec pos = t == 1 ? next : map_lane_point(plan.points[tick + t]);
            if (predicted_shot_hits(shot, pos, t)) return false;
        }
    }
    for (const Artillery& shell : artillery) {
        if (shell.ticks > 0 && distance(shell.pos,
            map_lane_point(plan.points[std::min(tick + shell.ticks, plan.count - 1)])) <= 2.55)
            return false;
    }
    origin = next;
    boost = accelerate;
    return true;
}

}  // namespace zcy
