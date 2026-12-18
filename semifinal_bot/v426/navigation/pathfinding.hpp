#pragma once

#include "../bot.hpp"

namespace zcy {

inline bool Bot::emergency_escape(const Tank& tank, Vec& goal) {
    const bool heavy = tank.role == "heavy";
    const double health_limit = heavy ? 64.0 : 40.0;
    if (tank.role == "scout" || tank.hp > health_limit ||
        plan_tower_shot(tank.pos, heavy, true).impact) {
        committed_escape.erase(tank.id);
        return false;
    }

    const Tank* nearest = siege_pursuer(tank);
    if (!nearest || nearest->hp <= tank.hp) {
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

inline Vec Bot::route(const Tank& tank, const Tank* threat, const std::vector<Vec>& assigned,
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

}  // namespace zcy
