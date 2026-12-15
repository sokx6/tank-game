#ifndef ZCY_SEMIFINAL_V93_BOT_HPP
#define ZCY_SEMIFINAL_V93_BOT_HPP

#include "../common/picojson.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace zcy {

constexpr double PI = 3.14159265358979323846;
constexpr double INF = 1e30;
using Json = picojson::value;

const Json& member(const Json& value, const char* key) {
    static const Json empty;
    return value.is<picojson::object>() ? value.get(key) : empty;
}

const Json& item(const Json& value, size_t index) {
    static const Json empty;
    return value.is<picojson::array>() ? value.get(index) : empty;
}

const picojson::array& array(const Json& value) {
    static const picojson::array empty;
    return value.is<picojson::array>() ? value.get<picojson::array>() : empty;
}

double number(const Json& value, double fallback = 0) {
    return value.is<double>() ? value.get<double>() : fallback;
}

double number(const Json& value, const char* key, double fallback = 0) {
    return number(member(value, key), fallback);
}

bool boolean(const Json& value, const char* key) {
    const Json& field = member(value, key);
    return field.is<bool>() && field.get<bool>();
}

std::string string(const Json& value, const char* key) {
    const Json& field = member(value, key);
    return field.is<std::string>() ? field.get<std::string>() : "";
}

struct Vec {
    double x = 0;
    double y = 0;
    Vec operator+(Vec other) const { return {x + other.x, y + other.y}; }
    Vec operator-(Vec other) const { return {x - other.x, y - other.y}; }
    Vec operator*(double scale) const { return {x * scale, y * scale}; }
    double length() const { return std::hypot(x, y); }
    Vec unit() const { double n = length(); return n > 1e-8 ? *this * (1 / n) : Vec{}; }
};

#include "replay_lanes.hpp"
#include "approaches.hpp"
#include "team_approaches.hpp"
#include "siege_openings.hpp"
#include "assault_routes.hpp"
#include "scout_routes.hpp"
#include "volley_stations.hpp"

double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
double distance(Vec a, Vec b) { return (a - b).length(); }
double clamp(double x, double lo, double hi) { return std::max(lo, std::min(hi, x)); }
double angle_difference(double a, double b) { return std::remainder(a - b, 2 * PI); }
Vec position(const Json& value) { return {number(value, "x"), number(value, "y")}; }

double segment_distance(Vec a, Vec b) {
    Vec delta = b - a;
    double denominator = dot(delta, delta);
    double t = denominator > 1e-10 ? clamp(-dot(a, delta) / denominator, 0, 1) : 0;
    return (a + delta * t).length();
}

struct Rect { double x, y, w, h; };
struct Cover { Rect rect; double hp; };

bool segment_intersects(Vec a, Vec b, const Rect& r) {
    double lo = 0, hi = 1;
    Vec d = b - a;
    const double p[] = {-d.x, d.x, -d.y, d.y};
    const double q[] = {a.x - r.x, r.x + r.w - a.x, a.y - r.y, r.y + r.h - a.y};
    for (int i = 0; i < 4; ++i) {
        if (std::abs(p[i]) < 1e-10) {
            if (q[i] < 0) return false;
        } else {
            double t = q[i] / p[i];
            if (p[i] < 0) lo = std::max(lo, t);
            else hi = std::min(hi, t);
            if (lo > hi) return false;
        }
    }
    return true;
}

struct Tank {
    int id = -1, side = 0, reload = 0, burst = 0, boost_cooldown = 2;
    std::string role, carried;
    Vec pos, velocity;
    double hp = 0, heading = 0, turret = 0, speed = 2.5, shield_hp = 0;
    bool skill_ready = false, shielded = false, guarded = false, reload_known = false;
};

struct Tower {
    Vec pos;
    double hp = 300;
    int shield = 0, locks = 3;
};

struct TowerShot {
    Vec aim;
    int impact = 0;  // Frames from the observed state. Zero means no shot.
};

struct TowerOffer {
    int tank_id, arrival, reload;
    double damage;
    bool burst;
};

struct TowerRound { int arrival; double damage; };

struct DuelShot {
    Vec aim;
    double damage = 0;
    int impact = 0;
    double total_damage = 0;
};

double mortar_damage_at(double gap) {
    if (gap > 2.5) return 0;
    return clamp(32.0 - 8.0 * std::max(0.0, gap - 0.5), 16.0, 32.0);
}

struct Defense {
    int defender_id = -1;
    const Tank* target = nullptr;
};

struct ScoutCover {
    const Tank* target = nullptr;
    Vec waypoint;
};

struct Interception {
    int assigned = -100, damaged = 0, retry_after = 0;
    double lowest_hp = 0;
};

struct Shot { Vec pos, dir; };
struct Artillery { Vec pos; int ticks; };
struct FriendlyFlight { Vec pos; int impact; };

struct History { Vec pos, velocity; int tick = -100; };

class Bot {
    int width = 36, height = 24, side = 0, tick = 0;
    std::string field_name;
    std::vector<Rect> walls, obstacles, grass;
    struct DriveIntent { Vec start, end; int tick = -2; };
    DriveIntent assault_intent;
    int last_hidden_contact = -100;
    Vec hidden_contact;
    std::vector<Cover> covers;
    std::vector<int> cover_cells;
    std::map<int, std::vector<int>> route_covers;
    std::vector<Vec> resource_points, active_resources;
    std::vector<Tank> allies, enemies;
    std::vector<Shot> shots;
    std::vector<Artillery> artillery;
    std::vector<FriendlyFlight> friendly_flights;
    std::map<int, FriendlyFlight> planned_flights;
    std::map<int, History> history;
    std::map<int, History> last_seen_enemy;
    std::map<int, int> enemy_last_fire;
    Tower towers[2];
    double damage_rate[2] = {0, 0};
    double previous_hp[2] = {-1, -1};
    int previous_tick = -1;
    std::map<int, Vec> waypoints;
    std::map<int, int> path_ticks;
    std::map<int, bool> path_defending;
    std::map<int, bool> close_escape_active;
    std::map<int, std::pair<int, Vec>> committed_escape;
    std::map<int, int> stalled_ticks;
    std::map<int, int> bypass_until;
    std::map<int, Vec> bypass_point;
    Vec assault_progress_pos;
    int assault_progress_tick = -1;
    std::map<int, int> race_push_until;
    std::map<int, const Approach*> approach_plan;
    std::map<int, int> approach_index;
    const AssaultRoute* assault_route = nullptr;
    int assault_cursor = 0;
    std::map<int, int> opening_cursor;
    std::map<int, const SiegeOpening*> opening_plan;
    std::array<std::array<std::vector<const VolleyStation*>, 4>, 3> station_book;
    std::vector<TowerRound> tower_rounds;
    std::vector<TowerOffer> tower_offers;
    int mortar_window_start = -1;
    std::map<std::pair<int, int>, Interception> interceptions;
    int tracked_sieger = -1;
    int last_grass_probe = -100;
    Vec grass_contact;
    int last_contact = -100;
    int last_progress = -100;
    double tracked_health = 0;

    bool free_point(Vec point, double radius = 0.38) const {
        if (point.x < radius || point.y < radius || point.x > width - radius || point.y > height - radius)
            return false;
        for (const Rect& r : obstacles) {
            Vec nearest{clamp(point.x, r.x, r.x + r.w), clamp(point.y, r.y, r.y + r.h)};
            if (distance(point, nearest) < radius - 1e-6) return false;
        }
        for (const Tower& tower : towers)
            if (distance(point, tower.pos) < 1.35 + radius - 1e-6) return false;
        return true;
    }

    bool clear_path(Vec a, Vec b) const {
        int steps = std::max(1, int(std::ceil(distance(a, b) / 0.2)));
        for (int i = 1; i <= steps; ++i)
            if (!free_point(a + (b - a) * (double(i) / steps))) return false;
        return true;
    }

    Vec drive_position(Vec start, Vec delta) const {
        Vec end = start + delta;
        if (clear_path(start, end)) return end;
        Vec slide{end.x, start.y};
        if (clear_path(start, slide)) return slide;
        slide = {start.x, end.y};
        return clear_path(start, slide) ? slide : start;
    }

    double next_move_speed(const Tank& tank, bool boost) const {
        if (boost && tank.boost_cooldown <= 1) return 3.625;
        return std::max(2.5, tank.speed - 0.05625);
    }

    bool clear_shot(Vec a, Vec b, double margin = 0) const {
        for (const Rect& wall : walls) {
            Rect bounds{wall.x - margin, wall.y - margin,
                        wall.w + 2 * margin, wall.h + 2 * margin};
            if (segment_intersects(a, b, bounds)) return false;
        }
        return true;
    }

    bool resource_blocks(Vec origin, Vec contact, double margin = 0.0) const {
        // The engine tests the segment inside the muzzle offset before spawning a shot.
        for (Vec station : active_resources)
            if (segment_distance(origin - station, contact - station) <= 0.72 + margin) return true;
        return false;
    }

    // Movement resolves before contact on every tick, including the launch tick.
    // Test only the part of the ray traversed on that tick, up to the tower rim.
    bool lane_intercepted(Vec start, Vec ray, double length, int release, bool check_screen) const {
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

    TowerShot plan_tower_shot(Vec origin, bool heavy, bool check_units, int release = 1,
                             bool check_screen = false) const {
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

    void read_map(const Json& map) {
        field_name = string(map, "name");
        for (auto& role : station_book)
            for (auto& phase : role) phase.clear();
        for (const VolleyStation& station : volley_stations)
            if (station.side == side && field_name == station.field)
                station_book[station.role][station.locks].push_back(&station);
        width = int(number(map, "width", 36));
        height = int(number(map, "height", 24));
        width = std::max(1, std::min(128, width));
        height = std::max(1, std::min(128, height));
        grass.clear();
        for (const Json& r : array(member(map, "grass"))) {
            grass.push_back({number(item(r, 0)), number(item(r, 1)),
                             number(item(r, 2)), number(item(r, 3))});
        }
        walls.clear();
        obstacles.clear();
        resource_points.clear();
        for (const Json& point : array(member(map, "resource_points")))
            resource_points.push_back({number(item(point, 0)), number(item(point, 1))});
        for (const std::string key : {"walls", "voids"}) {
            for (const Json& value : array(member(map, key.c_str()))) {
                if (array(value).size() < 4) continue;
                Rect rect{number(item(value, 0)), number(item(value, 1)),
                          number(item(value, 2)), number(item(value, 3))};
                obstacles.push_back(rect);
                if (key == "walls") walls.push_back(rect);
            }
        }
        covers.clear();
        cover_cells.assign(width * height, -1);
        for (const Json& value : array(member(map, "cover"))) {
            const Json& r = member(value, "rect");
            if (number(value, "hp") <= 0 || array(r).size() < 4) continue;
            Rect rect{number(item(r, 0)), number(item(r, 1)), number(item(r, 2)), number(item(r, 3))};
            int index = int(covers.size());
            covers.push_back({rect, number(value, "hp")});
            for (int y = std::max(0, int(rect.y)); y < std::min(height, int(rect.y + rect.h)); ++y)
                for (int x = std::max(0, int(rect.x)); x < std::min(width, int(rect.x + rect.w)); ++x)
                    cover_cells[y * width + x] = index;
        }
        route_covers.clear();
        path_ticks.clear();
        bypass_until.clear();
        bypass_point.clear();
        committed_escape.clear();
    }

    void update_enemy_reload(const Json& state) {
        for (const Json& effect : array(member(state, "fx"))) {
            if (!item(effect, 0).is<std::string>() || item(effect, 0).get<std::string>() != "fire" ||
                int(number(item(effect, 1), -1)) != 1 - side) continue;
            const Vec muzzle{number(item(effect, 2)), number(item(effect, 3))};
            const int known_id = int(number(item(effect, 4), -1));
            const Tank* source = nullptr;
            for (const Tank& enemy : enemies) {
                const double extension = enemy.role == "heavy" ? 0.0 : 0.50;
                const Vec heading{std::cos(enemy.turret), std::sin(enemy.turret)};
                const bool matches = known_id >= 0 ? enemy.id == known_id :
                    segment_distance(enemy.pos - muzzle, enemy.pos + heading * extension - muzzle) <= 0.09;
                if (!matches) continue;
                if (source) { source = nullptr; break; }
                source = &enemy;
            }
            if (source) enemy_last_fire[source->id] = tick;
        }
        for (Tank& enemy : enemies) {
            const auto last = enemy_last_fire.find(enemy.id);
            if (enemy.reload_known || last == enemy_last_fire.end()) continue;
            const int elapsed = tick - last->second;
            const int cycle = enemy.role == "heavy" ? 35 : 15;
            // A burst can still release its second shot three frames later.
            if (elapsed >= cycle || (enemy.role == "assault" && elapsed < 3)) continue;
            enemy.reload = cycle - elapsed;
            enemy.reload_known = true;
        }
    }

    void read_state(const Json& state) {
        tick = int(number(state, "tick"));
        tower_rounds.erase(std::remove_if(tower_rounds.begin(), tower_rounds.end(),
            [this](const TowerRound& shot) { return shot.arrival <= tick; }), tower_rounds.end());
        tower_offers.clear();
        allies.clear();
        enemies.clear();
        shots.clear();
        artillery.clear();
        active_resources.clear();
        for (const Json& resource : array(member(state, "resources"))) {
            int id = int(number(resource, "id", -1));
            if (id >= 0 && size_t(id) < resource_points.size() && number(resource, "hp") > 0)
                active_resources.push_back(resource_points[id]);
        }
        for (const Json& value : array(member(state, "towers"))) {
            int owner = int(number(value, "side", -1));
            if (owner < 0 || owner > 1) continue;
            const int remaining_locks = int(number(value, "locks", 3));
            if (owner != side && remaining_locks != towers[owner].locks) path_ticks.clear();
            towers[owner] = {position(value), number(value, "hp", 300),
                             int(number(value, "shield_ticks")), remaining_locks};
        }
        if (previous_tick >= 0 && tick > previous_tick) {
            double elapsed = (tick - previous_tick) / 10.0;
            for (int owner = 0; owner < 2; ++owner) {
                double loss = std::max(0.0, previous_hp[owner] - towers[owner].hp);
                double decay = std::exp(-elapsed / 5.0);
                damage_rate[owner] = damage_rate[owner] * decay + (loss / elapsed) * (1 - decay);
            }
        }
        previous_tick = tick;
        for (int owner = 0; owner < 2; ++owner) previous_hp[owner] = towers[owner].hp;

        for (const Json& value : array(member(state, "tanks"))) {
            Tank tank;
            tank.id = int(number(value, "id", -1));
            tank.side = int(number(value, "side", -1));
            tank.role = string(value, "role");
            tank.pos = position(value);
            tank.hp = number(value, "hp");
            tank.shield_hp = number(value, "shield_hp");
            tank.shielded = boolean(value, "shield");
            tank.guarded = array(member(value, "guard")).size() >= 4;
            const Json& reload = member(value, "reload");
            tank.reload_known = reload.is<double>();
            tank.reload = int(number(reload));
            tank.burst = int(number(member(value, "effects"), "burst"));
            tank.heading = number(value, "heading") * PI / 180;
            tank.turret = number(value, "turret_heading") * PI / 180;
            tank.speed = number(value, "move_speed", 2.5);
            tank.boost_cooldown = int(number(value, "boost_cooldown", 2));
            tank.skill_ready = boolean(value, "skill_ready");
            tank.carried = string(value, "item");
            if (tank.id < 0 || tank.hp <= 0) continue;
            History& old = history[tank.id];
            int age = tick - old.tick;
            if (tank.side == side) {
                if (age > 0 && age <= 2 && distance(tank.pos, old.pos) < 0.035)
                    ++stalled_ticks[tank.id];
                else
                    stalled_ticks[tank.id] = 0;
            }
            if (age > 0 && age <= 3) {
                Vec observed = (tank.pos - old.pos) * (1.0 / age);
                if (observed.length() <= 0.5) tank.velocity = old.velocity * 0.35 + observed * 0.65;
            }
            if (tank.side == side && stalled_ticks[tank.id] >= 6 &&
                !plan_tower_shot(tank.pos, tank.role == "heavy", false).impact)
                race_push_until[tank.id] = tick + 28;
            old = {tank.pos, tank.velocity, tick};
            if (tank.side != side) last_seen_enemy[tank.id] = old;
            (tank.side == side ? allies : enemies).push_back(tank);
        }
        update_enemy_reload(state);
        for (const Json& value : array(member(state, "shots"))) {
            if (array(value).size() < 5 || int(number(item(value, 2), side)) == side) continue;
            shots.push_back({{number(item(value, 0)), number(item(value, 1))},
                             Vec{number(item(value, 3)), number(item(value, 4))}.unit()});
        }
        friendly_flights.erase(std::remove_if(friendly_flights.begin(), friendly_flights.end(),
            [this](const FriendlyFlight& flight) { return flight.impact <= tick; }), friendly_flights.end());
        for (const Json& value : array(member(state, "artillery"))) {
            if (array(value).size() < 3) continue;
            Artillery shell{{number(item(value, 0)), number(item(value, 1))}, int(number(item(value, 2)))};
            // Only mortar shots confirmed from our own firing action are excluded from threat checks.
            bool ours = std::any_of(friendly_flights.begin(), friendly_flights.end(),
                [&](const FriendlyFlight& known) {
                    return known.impact == tick + shell.ticks && distance(known.pos, shell.pos) < 0.45;
                });
            if (!ours) artillery.push_back(shell);
        }
    }

    double estimated_time(int owner) const {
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

    double nearby_tower_hit(const Tank& tank) const {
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

    double tank_incoming_risk(const Tank& attacker, Vec point, int arrival) const {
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

    bool incoming_mortar_targets(const Tank& ally, int horizon) const {
        for (const Artillery& shell : artillery) {
            if (shell.ticks > horizon) continue;
            Vec predicted = ally.pos + ally.velocity * shell.ticks;
            if (mortar_damage_at(distance(predicted, shell.pos)) > 0) return true;
        }
        return false;
    }

    bool threatens_sieger(const Tank& enemy, const Tank& ally) const {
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

    const Tank* siege_pursuer(const Tank& tank) const {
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

    double pursuit_exposure(const Tank& pursuer, Vec point, double frames) const {
        Vec origin = pursuer.pos + pursuer.velocity * std::min(5.0, frames);
        if (!free_point(origin)) origin = pursuer.pos;
        const double gap = distance(origin, point);
        if (gap >= 4.2 || !clear_shot(origin, point)) return 0;
        return 4.2 - gap;
    }

    bool enemy_blocks_path(const Tank& tank, Vec destination) const {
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

    bool clear_wall_contact(const Tank& tank, Vec& goal) const {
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

    Vec scout_screen(const Tank& scout, const std::vector<Vec>& assigned) const {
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

    ScoutCover plan_scout_cover(const Tank& scout) const {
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

    bool rescue_assault(const Tank& scout, const Tank& assault, ScoutCover& escort) const {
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
    bool cut_off_assault(const Tank& scout, const Tank& enemy, Vec predicted, Vec& waypoint) const {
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
    bool recover_contact(const Tank& scout, Vec& entry) {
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
    bool screen_assault(const Tank& scout, const Tank& runner, Vec& goal) const {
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

    ScoutCover intercept_sieger(const Tank& scout) {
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

    Defense plan_defense() {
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

    DuelShot duel_shot(const Tank& tank, Vec origin, const Tank& enemy) const {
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

    DuelShot escort_shot(const Tank& tank, Vec origin, bool supporting_siege, bool reserve_for_tower) const {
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
    DuelShot approach_volley(const Tank& tank, Vec origin, Vec waypoint) const {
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

    const Tank* select_enemy(const Tank& tank) const {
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

    Vec map_lane_point(Vec point) const {
        if (side == 0) return point;
        bool rotated = resource_points.size() == 2 &&
            std::abs(resource_points[0].y - resource_points[1].y) > 0.01;
        return {width - point.x, rotated ? height - point.y : point.y};
    }

    bool scout_approach(const Tank& tank, Vec& goal) const {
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

    bool coordinated_opening(const Tank& tank, Vec& goal) {
        if (tick >= 128 || tank.hp <= 48 || towers[1 - side].locks < 3) return false;
        int& cursor = opening_cursor[tank.id];
        if (cursor < 0) return false;
        for (const SiegeOpening& plan : siege_openings) {
            if (field_name != plan.field || tank.role != plan.role) continue;
            // Use progress along the lane, so a delayed runner can still round the
            // correct corner. Never drive back to an earlier sample after a boost.
            int join = cursor;
            double nearest = INF;
            for (int i = cursor; i < std::min(plan.count, cursor + 13); ++i) {
                const double gap = distance(tank.pos, map_lane_point(plan.points[i]));
                if (gap < nearest) { nearest = gap; join = i; }
            }
            if (nearest > 3.2) break;
            if (join == cursor && tick > cursor + 12 && nearest < 0.35)
                while (join + 1 < plan.count && distance(tank.pos, map_lane_point(plan.points[join + 1])) < 0.25) ++join;
            cursor = join;
            for (int i = std::min(join + 12, plan.count - 1); i > join; --i) {
                Vec point = map_lane_point(plan.points[i]);
                double gap = distance(tank.pos, point);
                if (gap < 0.22 || gap > 4.5 || !clear_path(tank.pos, point)) continue;
                if (enemy_blocks_path(tank, point)) continue;
                opening_plan[tank.id] = &plan;
                goal = point;
                return true;
            }
            break;
        }
        // A blocked or completed opener hands off to dynamic planning for good.
        cursor = -1;
        return false;
    }

    double tower_hit_time(const Tank& tank, Vec origin, const TowerShot& shot, double travel) const {
        const Vec direction = shot.aim - origin;
        const double heading = std::atan2(direction.y, direction.x);
        const double turn = std::ceil(std::abs(angle_difference(heading, tank.turret)) / (PI / 5));
        const double arrival = std::ceil(travel * 10.0 / tank.speed);
        const double opening = towers[1 - side].shield - shot.impact + 1;
        return std::max({1.0, arrival, turn, double(tank.reload), opening}) + shot.impact - 1;
    }

    bool approach_assault_lane(const Tank& tank, Vec& goal, double& hit_time) {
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

    // Compare paths up to their first usable tower shot. A runner can join a
    // different recorded approach only by driving to a visible, passable point.
    double approach_cost(const Tank& tank, const Approach& path, int& join) const {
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

    bool follow_approach(const Tank& tank, Vec& waypoint) {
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

    const OpeningLane* select_opening(const Tank& tank) const {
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

    Vec mortar_station(const Tank& tank, Vec point, const std::vector<Vec>& assigned) const {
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

    Vec after_tower_pulse(Vec point) const {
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

    // Look for a reachable firing station before pursuing a recorded route into traffic.
    bool nearby_firing_lane(const Tank& tank, Vec& goal, double* hit_time = nullptr) const {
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
        if (current.impact && !(heavy && current_damage < 31.5) &&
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

    bool scout_interception_pays(const Tank& scout, const ScoutCover& chase,
                                 const Tank* assault, double tower_hit) const {
        if (!chase.target || chase.target->shielded || chase.target->guarded) return false;
        const Tank& enemy = *chase.target;
        const Tower& home = towers[side];
        const Vec homeward = home.pos - enemy.pos;
        const bool attacks_home = enemy.role == "heavy" ? homeward.length() <= 11.5 :
            homeward.length() <= 13.85 && clear_shot(enemy.pos, home.pos);
        const bool approaching_home = enemy.role == "assault" && homeward.length() <= 20.0 &&
            dot(enemy.velocity, homeward.unit()) > 0.06;
        const bool threatens_assault = assault && threatens_sieger(enemy, *assault);
        if (!attacks_home && !approaching_home && !threatens_assault) return false;

        const double travel = distance(scout.pos, chase.waypoint) * 10.0 / scout.speed;
        const DuelShot shot = duel_shot(scout, chase.waypoint, enemy);
        if (!shot.impact || shot.damage <= 0) return false;
        double finish = std::max(travel, double(shot.impact)) +
            (std::ceil(enemy.hp / shot.damage) - 1.0) * 15.0;
        // A distant, moving target can leave the firing lane between shells.
        if (distance(chase.waypoint, enemy.pos) > 4.0 && enemy.velocity.length() > 0.10)
            finish += 15.0;
        if (finish < 12.0) return true;
        if (towers[1 - side].locks == 0 && tower_hit < INF && tower_hit + 15.0 < finish)
            return false;
        const double home_time = estimated_time(side) * 10.0;
        const double first_hit = tower_hit < INF ? tower_hit :
            std::max(0.0, distance(scout.pos, towers[1 - side].pos) - 13.8) * 10.0 / scout.speed + 13.0;
        const double deadline = std::min(home_time, first_hit + (enemy.role == "assault" ? 35.0 : 15.0));
        return finish <= deadline;
    }

    bool volley_position(const Tank& tank, Vec& goal) const {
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

    bool wait_for_mortar_finisher(const Tank& tank, Vec origin, Vec waypoint, Vec direction,
                                  const TowerShot& shot) {
        const Tower& tower = towers[1 - side];
        const double damage_now = mortar_damage_at(distance(shot.aim, tower.pos));
        const double phase_hp = tower.hp - tower.locks * 75.0;
        if (tank.hp <= 32 || damage_now >= std::min(phase_hp, 32.0) || shot.impact == tower.shield)
            return false;
        const Vec route = (waypoint - origin).unit();
        const bool opening = tower.locks == 3 && tick < 165;
        if (!opening && dot(direction, route) < 0.65) return false;

        // Compare which launch ends this tower phase first, including friendly rounds already airborne.
        constexpr int max_wait = 12;
        constexpr int horizon = max_wait + 11;
        const int vulnerable = std::max(1, tower.shield);
        std::array<double, horizon + 1> friendly_damage{};
        for (const TowerRound& round : tower_rounds) {
            int arrival = round.arrival - tick;
            if (arrival >= vulnerable && arrival <= horizon) friendly_damage[arrival] += round.damage;
        }
        // Include the direct vehicles that can already see the tower. One ready
        // offer represents the same round as the corresponding tank's forecast.
        if (opening) {
            if (mortar_window_start < 0) mortar_window_start = tick;
            if (tick - mortar_window_start >= max_wait) return false;
            for (const Tank& ally : allies) {
                if (ally.role == "heavy" || ally.burst > 0) continue;
                const auto pending = std::find_if(tower_offers.begin(), tower_offers.end(),
                    [&](const TowerOffer& offer) { return offer.tank_id == ally.id; });
                const TowerShot lane = plan_tower_shot(ally.pos, false, true, std::max(1, ally.reload), true);
                int due = 0;
                if (pending != tower_offers.end()) {
                    due = pending->arrival;
                    if (pending->burst) friendly_damage[due + 3] += pending->damage;
                } else if (lane.impact) {
                    const Vec ray = lane.aim - ally.pos;
                    const double angle = std::atan2(ray.y, ray.x);
                    if (std::abs(angle_difference(angle, ally.turret)) > PI / 5) continue;
                    due = std::max(1, ally.reload) + lane.impact - 1;
                }
                if (due > 0 && due <= horizon)
                    friendly_damage[due] += ally.role == "assault" ? 16.0 : 10.0;
            }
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
        if (opening) {
            // Route waypoints can end at the edge of splash range. Follow the
            // actual turn and collision rules beyond that first waypoint.
            const Vec toward = (tower.pos - origin).unit();
            if (dot(origin - tank.pos, toward) < 0.04) return false;
            double heading = tank.heading;
            drive_step(direction, heading, next_move_speed(tank, false));
            Vec position = origin;
            const int budget = max_wait - (tick - mortar_window_start);
            const Vec travel = (origin - tank.pos).unit();
            for (int delay = 1; delay <= budget; ++delay) {
                const double speed = std::max(2.5, tank.speed - 0.05625 * (delay + 1));
                const Vec direct = (tower.pos - position).unit();
                Vec next = position;
                double next_heading = heading;
                for (Vec course : {travel, direct, (waypoint - position).unit()}) {
                    double turn = heading;
                    const Vec candidate = drive_position(position, drive_step(course, turn, speed));
                    if (distance(candidate, tower.pos) >= distance(next, tower.pos) - 0.01) continue;
                    bool blocked = false;
                    for (const auto* team : {&allies, &enemies}) {
                        for (const Tank& other : *team) {
                            if (other.id == tank.id) continue;
                            const Vec future = other.pos + other.velocity * std::min(delay + 1, 5);
                            if (distance(candidate, future) < 0.78) blocked = true;
                        }
                    }
                    if (!blocked) { next = candidate; next_heading = turn; }
                }
                if (distance(next, position) < 0.01) break;
                heading = next_heading;
                position = next;
                double exposure = 0;
                for (const Artillery& shell : artillery)
                    if (shell.ticks <= delay + 1) exposure += mortar_damage_at(distance(position, shell.pos));
                for (const Tank& enemy : enemies) {
                    if (enemy.role == "heavy" || (enemy.reload_known && enemy.reload > delay + 1)) continue;
                    if (distance(position, enemy.pos) > 5.0 || !clear_shot(enemy.pos, position)) continue;
                    exposure += enemy.role == "assault" ? (delay >= 3 ? 48.0 : 24.0) : 16.0;
                }
                if (exposure >= tank.hp + tank.shield_hp) break;
                const TowerShot later = plan_tower_shot(position, true, false);
                if (!later.impact) break;
                const double damage = mortar_damage_at(distance(later.aim, tower.pos));
                if (phase_end(delay + later.impact, damage) < end_if_fired) return true;
                // Compare extra damage to the fraction of a reload spent closing.
                const double gain = std::min(phase_hp, damage) - damage_now;
                if (end_if_fired > horizon && gain > delay * 32.0 / 35.0 &&
                    (damage >= std::min(31.6, phase_hp) || gain >= 10.0)) return true;
                if (damage >= 32.0) break;
            }
            return false;
        }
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

    // During a shield, launch from far enough away to begin the next reload early.
    // After release, drive down the same line so the second round has a shorter flight.
    bool stage_direct_volley(const Tank& tank, Vec& goal) const {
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

    // The last tower phase has no further knockback. Use the reload and shield
    // window to shorten the flight of the finishing mortar without giving up
    // an earlier shell from the current position.
    bool stage_mortar_finish(const Tank& tank, Vec& goal) const {
        const Tower& tower = towers[1 - side];
        const TowerShot current = plan_tower_shot(tank.pos, true, false);
        if (!current.impact || distance(tank.pos, tower.pos) <= 4.5) return false;
        const int current_due = int(tower_hit_time(tank, tank.pos, current, 0.0));
        const int current_launch = current_due - current.impact + 1;
        const int horizon = std::min(18, std::max(1, current_due - 5));
        const double current_damage = mortar_damage_at(distance(current.aim, tower.pos));
        const Vec forward = (tower.pos - tank.pos).unit();
        const Vec across{-forward.y, forward.x};
        double best = current_due;
        goal = tank.pos;
        for (double angle : {0.0, 0.40, -0.40, 0.80, -0.80, 1.20, -1.20}) {
            const Vec direction = forward * std::cos(angle) + across * std::sin(angle);
            double heading = tank.heading;
            Vec point = tank.pos;
            double exposure = 0.0;
            for (int step = 1; step <= horizon; ++step) {
                const double speed = std::max(2.5, tank.speed - 0.05625 * step);
                const Vec delta = drive_step(direction, heading, speed);
                if (delta.length() < 0.03) continue;
                const Vec next = drive_position(point, delta);
                if (distance(next, point) < 0.03 || !clear_path(tank.pos, next) || enemy_blocks_path(tank, next))
                    break;
                bool crowded = false;
                for (const Tank& ally : allies) {
                    if (ally.id != tank.id && distance(next, ally.pos + ally.velocity * std::min(step, 5)) < 0.82)
                        crowded = true;
                }
                if (crowded) break;
                for (const Tank& enemy : enemies)
                    exposure = std::max(exposure, tank_incoming_risk(enemy, next, step) -
                                                 tank_incoming_risk(enemy, tank.pos, step));
                point = next;
                const TowerShot shot = plan_tower_shot(point, true, false);
                if (!shot.impact) continue;
                const double damage = mortar_damage_at(distance(shot.aim, tower.pos));
                if (damage < std::min(tower.hp, current_damage)) continue;
                const Vec aim = shot.aim - point;
                const int turn = int(std::ceil(std::abs(angle_difference(std::atan2(aim.y, aim.x), tank.turret)) / (PI / 5)));
                const int launch = std::max({step, tank.reload, turn, tower.shield - shot.impact + 1});
                const int due = launch + shot.impact - 1;
                if (due > current_due || (due == current_due && launch > current_launch)) continue;
                const double value = double(due) + 0.17 * step + exposure -
                    0.12 * (std::min(damage, tower.hp) - std::min(current_damage, tower.hp));
                if (value < best) {
                    best = value;
                    goal = point;
                }
            }
        }
        return true;
    }

    // Move along a firing lane while reloading. Inside the pulse radius, only
    // use positions whose approach and post-pulse position retain the lane.
    bool advance_on_tower(const Tank& tank, const std::vector<Vec>& assigned, Vec& goal) const {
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

    const Tank* approaching_guard(const Tank& tank) const {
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

    bool reposition_mortar(const Tank& tank, const Tank& pursuer, Vec& goal) const {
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

    bool emergency_escape(const Tank& tank, Vec& goal) {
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

    Vec route(const Tank& tank, const Tank* threat, const std::vector<Vec>& assigned,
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

    bool boost_for_move(const Tank& tank, Vec waypoint, const Tank* threat) const {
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

    Vec movement(const Tank& tank, Vec waypoint, bool boost, const Tank* pursuer,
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

    static Vec drive_step(Vec command, double& heading, double speed) {
        if (command.length() < 1e-8) return {};
        double direction = std::atan2(command.y, command.x);
        double turn = angle_difference(direction, heading);
        if (std::abs(turn) > PI / 2) turn = angle_difference(direction + PI, heading);
        heading += clamp(turn, -PI / 10, PI / 10);
        if (std::abs(turn) > PI / 4) return {};
        double forward = std::min(1.0, command.length()) * std::cos(direction - heading);
        return Vec{std::cos(heading), std::sin(heading)} * (0.1 * speed * forward);
    }

    bool cover_aim(Vec origin, const Rect& rect, bool heavy, Vec& aim) const {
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

    const Cover* opening_shot(const Tank& tank, Vec origin, Vec& target) const {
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
    void check_hidden_blocker(const Tank& tank) {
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

    bool assault_escape_blocker(const Tank& tank, Vec& escape_goal) const {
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
    bool opening_drive(const Tank& tank, const SiegeOpening& plan, bool& boost,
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
        for (const Artillery& shell : artillery) {
            if (shell.ticks > 0 && distance(shell.pos,
                map_lane_point(plan.points[std::min(tick + shell.ticks, plan.count - 1)])) <= 2.55)
                return false;
        }
        origin = next;
        boost = accelerate;
        return true;
    }

    Json action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target, bool scout_siege) {
        const Tank* pursuer = threat ? nullptr : siege_pursuer(tank);
        const Tank* guard = threat ? nullptr : approaching_guard(tank);
        const Tank* pressure = guard ? guard : pursuer;
        const auto escape_state = close_escape_active.find(tank.id);
        const bool emergency_retreat = escape_state != close_escape_active.end() && escape_state->second;
        if (tank.role == "heavy" && pressure && !emergency_retreat)
            reposition_mortar(tank, *pressure, waypoint);
        const Tank* screened = nullptr;
        if (tank.role == "scout" && cover_target && screen_assault(tank, *cover_target, waypoint))
            screened = cover_target;
        Vec escape_goal;
        if (!threat && tank.role == "assault" && enemy_blocks_path(tank, waypoint) &&
            assault_escape_blocker(tank, escape_goal)) waypoint = escape_goal;
        bool boost = boost_for_move(tank, waypoint, threat);
        const bool leaving_spawn = tank.role == "scout" && tick < 12 && !threat && !cover_target &&
            enemies.empty() && distance(tank.pos, towers[side].pos) < 3.6;
        const Tank* moving_threat = tank.role != "scout" && pressure && pressure->role != "heavy"
            ? pressure : nullptr;
        const Tank* contact = threat ? threat : cover_target ? cover_target :
            tank.role == "assault" ? pursuer : nullptr;
        if (tank.role == "heavy" || (contact && (contact->shielded || contact->guarded ||
            distance(tank.pos, contact->pos) > 4.2))) contact = nullptr;
        Vec direction = leaving_spawn ? (waypoint - tank.pos).unit() :
            movement(tank, waypoint, boost, moving_threat, screened, contact);
        double heading = tank.heading;
        Vec origin = drive_position(tank.pos, drive_step(direction, heading, next_move_speed(tank, boost)));
        for (const auto* group : {&allies, &enemies}) {
            for (const Tank& other : *group) {
                if (other.id != tank.id &&
                    segment_distance(tank.pos - other.pos, origin - other.pos - other.velocity) < 0.76)
                    origin = tank.pos;
            }
        }
        double turn = 0, throttle = 0;
        const auto opening_it = opening_plan.find(tank.id);
        const bool tracing = !threat && !emergency_retreat && tank.role != "scout" &&
            opening_it != opening_plan.end() && opening_drive(tank, *opening_it->second, boost, turn, throttle, origin);
        if (tracing) direction = (origin - tank.pos).unit();
        if (tank.role == "assault") assault_intent = {tank.pos, origin, tick};
        const Tower& tower = towers[1 - side];
        const bool heavy = tank.role == "heavy";
        const TowerShot shot = plan_tower_shot(origin, heavy, true, 1, tank.role == "assault");
        Vec target = shot.impact ? shot.aim : tower.pos;
        const Tank* chosen = threat ? threat : cover_target ? cover_target : pursuer ? pursuer : select_enemy(tank);
        double nearest = chosen ? distance(tank.pos, chosen->pos) : INF;
        bool tower_available = shot.impact && tower.shield <= shot.impact;
        // An attacker may use a long shield window for a duel if it can reload for the opening.
        int reload_cycle = heavy ? 35 : 15;
        bool reserve_for_tower = shot.impact && tower.shield < shot.impact + reload_cycle;
        // A mortar may round a corner or be pushed a few cells away while already loaded.
        // Keep that round for the tower if a short approach beats the next reload.
        if (!shot.impact && !threat && tower.shield < reload_cycle) {
            // A waypoint is just one leg of a route. A tank may already be near
            // tower range before it can see a firing position from that waypoint.
            const double range = heavy ? 11.5 : 13.55;
            const double steps_to_range = std::max(0.0, distance(origin, tower.pos) - range)
                * 10.0 / next_move_speed(tank, boost);
            reserve_for_tower = steps_to_range < reload_cycle;
        }
        // A stationary blocker can leave the route planner with the current
        // cell as its waypoint. Testing that zero-length leg misses the block.
        const bool pinned = !shot.impact && !heavy && !threat && !cover_target && pursuer &&
            !pursuer->shielded && nearest <= 1.65 && stalled_ticks[tank.id] >= 4 &&
            clear_shot(origin, pursuer->pos);
        DuelShot duel;
        if (!threat && !heavy && !cover_target && !pinned) duel = escort_shot(tank, origin, shot.impact > 0, reserve_for_tower);
        bool escort = duel.damage > 0;
        if (!escort && chosen) duel = duel_shot(tank, origin, *chosen);

        // A visible close pursuer can take the lane away even when the tower
        // is nominally within range. Spend the loaded shell where it can land.
        bool counterattack = false;
        if (tank.role == "assault" && pursuer && pursuer->role != "heavy" &&
            !pursuer->shielded && !pursuer->guarded && !tower_available && tank.reload <= 5) {
            const double gap = distance(origin, pursuer->pos);
            const bool screening = !shot.impact && plan_tower_shot(origin, false, false).impact;
            if (gap <= 4.2) {
                const DuelShot reply = !escort && chosen == pursuer ? duel : duel_shot(tank, origin, *pursuer);
                const bool first = pursuer->reload_known && pursuer->reload > reply.impact &&
                    (screening || enemy_blocks_path(tank, waypoint));
                if ((gap <= 2.8 || screening || first) && reply.impact &&
                    reply.impact <= std::max(5, tank.reload + 2)) {
                    duel = reply;
                    escort = false;
                    chosen = pursuer;
                    nearest = gap;
                    counterattack = true;
                }
            }
        }
        // A mortar loaded just before reaching the tower gets only one of these
        // two shots. Breaking out pays off if this shell can remove the blocker
        // or the tank is within one hostile salvo of being destroyed.
        bool surrounded = false;
        if (heavy && !shot.impact && chosen && duel.damage && tank.hp < 85) {
            int close_enemies = 0;
            for (const Tank& enemy : enemies)
                if (distance(origin, enemy.pos) < 7.5) ++close_enemies;
            surrounded = close_enemies >= 2 && (duel.damage >= chosen->hp || tank.hp <= 32);
        }
        bool blocking_mortar = heavy && !shot.impact && chosen && nearest < 2.4 && !chosen->shielded &&
            (duel.damage >= chosen->hp || (tank.hp <= 32 && duel.damage > 0));
        const bool quick_elimination = chosen && !chosen->shielded && nearest < 4.0 &&
            duel.impact > 0 && duel.damage >= chosen->hp;
        const bool burst_finish = tank.role == "assault" && pursuer && pursuer->role != "heavy" &&
            chosen == pursuer && !escort && !pursuer->shielded && !pursuer->guarded && !tower_available &&
            tank.skill_ready && duel.damage > 0 && nearest <= 2.2 &&
            pursuer->hp <= 2 * duel.damage && pursuer->reload > duel.impact + 3;
        const bool break_pursuit = pursuer && !pursuer->shielded && duel.impact > 0 &&
            (!shot.impact || tower.shield > shot.impact) &&
            (heavy || pinned || quick_elimination || burst_finish || counterattack || enemy_blocks_path(tank, waypoint) ||
             (tank.role != "assault" && tank.hp <= 48));
        bool engage = duel.total_damage > 0 &&
            (escort || surrounded || blocking_mortar || threat || quick_elimination ||
             break_pursuit || cover_target || !reserve_for_tower);
        if (cover_target && cover_target->shielded) engage = false;
        if (heavy && engage && !threat && reserve_for_tower &&
            (shot.impact || plan_tower_shot(waypoint, true, false).impact)) {
            // Keep the mortar loaded for the next tower volley when the current lane reaches it.
            const bool at_risk = pursuer && tank.hp <=
                (pursuer->role == "assault" && nearest <= 2.6 ? 48.0 : 32.0);
            const bool clustered_pursuers = !shot.impact && pursuer && nearest < 3.8 &&
                duel.total_damage >= 1.5 * 32.0;
            const bool useful_relief = at_risk && (!shot.impact || duel.damage >= chosen->hp ||
                duel.total_damage >= 48.0);
            engage = quick_elimination || blocking_mortar || useful_relief || clustered_pursuers;
        }
        if (heavy && engage && !threat && !shot.impact && reserve_for_tower && tank.hp > 32 &&
            tower.locks == 3 && !quick_elimination && !enemy_blocks_path(tank, waypoint)) {
            // Shooting a nearby pair on the way in costs a whole 35-tick reload.
            engage = false;
        }
        if (heavy && engage && !threat && !shot.impact && reserve_for_tower && tank.hp > 48 &&
            opening_plan.count(tank.id) && !quick_elimination && !surrounded) engage = false;
        if (heavy && tower_available && !threat && engage && chosen) {
            // Spending the next 35 ticks reloading only pays if a pursuer can
            // actually be removed before it fires again. A moving scout can
            // leave the lethal part of the blast during the flight.
            const double escape = chosen->speed * duel.impact / 10.0;
            const double worst_gap = distance(chosen->pos, duel.aim) + escape;
            const bool saves_volley = !chosen->shielded && chosen->reload_known &&
                chosen->reload > duel.impact && mortar_damage_at(worst_gap) >= chosen->hp;
            const double remaining = tower.hp - tower.locks * 75.0;
            const double available = mortar_damage_at(distance(shot.aim, tower.pos));
            engage = saves_volley && remaining > available && tank.hp > 16.0;
        }
        if ((tank.burst && !threat) || scout_siege) {
            if (tower_available || (scout_siege && shot.impact && reserve_for_tower)) engage = false;
        }
        if (engage) {
            target = duel.aim;
        } else if (cover_target && !tower_available) {
            target = duel.impact ? duel.aim : cover_target->pos;
        } else if (!shot.impact && chosen && !reserve_for_tower) {
            target = chosen->pos;
        }
        if (tank.role == "assault" && !threat && !quick_elimination && !break_pursuit) {
            // Keep the assault gun on the tower while the other roles handle routine duels.
            engage = false;
            target = shot.impact ? shot.aim : tower.pos;
        }
        Vec opening;
        const Cover* gate = !threat && !shot.impact ? opening_shot(tank, origin, opening) : nullptr;
        if (gate && (escort || blocking_mortar || break_pursuit || cover_target)) gate = nullptr;
        bool early_volley = false;
        if (!gate && !threat && !cover_target && !shot.impact && !quick_elimination && !pinned && !counterattack) {
            DuelShot free_shot = approach_volley(tank, origin, waypoint);
            if (free_shot.impact) {
                duel = free_shot;
                engage = true;
                target = duel.aim;
                early_volley = true;
            }
        }
        const bool blocked_by_grass = tank.role == "assault" && !engage && !threat && !gate &&
            !tower_available && tick - last_hidden_contact <= 6 && stalled_ticks[tank.id] >= 3 &&
            distance(tank.pos, hidden_contact) <= 1.1 && clear_shot(tank.pos, hidden_contact);
        if (blocked_by_grass) {
            // A failed move also leaves the launch position at the observed coordinate.
            origin = tank.pos;
            target = hidden_contact;
        }
        const bool probing = tank.role == "scout" && last_grass_probe == tick;
        const bool probe_shot = probing && tick - last_contact <= 3 && distance(origin, grass_contact) < 2.15 &&
            clear_shot(origin, grass_contact) && !resource_blocks(origin, grass_contact);
        if (probing) {
            engage = probe_shot;
            if (probe_shot || !tower_available) target = grass_contact;
            else target = shot.aim;
        }
        if (gate) { engage = false; target = opening; }
        double gap = distance(origin, target);
        bool fire = probe_shot || gate || blocked_by_grass || (engage ? duel.total_damage > 0 : tower_available);
        const double aim = std::atan2(target.y - origin.y, target.x - origin.x);
        const bool can_release = tank.reload <= 1 &&
            std::abs(angle_difference(aim, tank.turret)) <= PI / 5 + 1e-5;
        if (fire && heavy && !gate && !engage && can_release &&
            wait_for_mortar_finisher(tank, origin, waypoint, direction, shot)) fire = false;
        picojson::object result;
        result["id"] = Json(double(tank.id));
        if (tracing) {
            result["turn"] = Json(turn);
            result["forward"] = Json(throttle);
        } else {
            result["x"] = Json(direction.x);
            result["y"] = Json(direction.y);
        }
        result["aim"] = Json(aim);
        result["fire"] = Json(fire);
        if (tank.role == "heavy") result["range"] = Json(clamp(gap, 1.0, 9.0));
        bool shield = false;
        if (tank.role == "scout" && tank.skill_ready) {
            for (const Shot& incoming : shots) {
                Vec run = incoming.dir * 4.8;
                double along = dot(origin - incoming.pos, incoming.dir);
                if (along > 0 && along < 4.8 &&
                    segment_distance(incoming.pos - origin, incoming.pos + run - origin) < 0.85 &&
                    clear_shot(incoming.pos, origin)) shield = true;
            }
            for (const Artillery& incoming : artillery)
                if (incoming.ticks <= 6 && distance(origin, incoming.pos) < 2.7) shield = true;
            for (const Tank& enemy : enemies)
                if (distance(enemy.pos, origin) < 5 && tank_incoming_risk(enemy, origin, 2) > 1.4)
                    shield = true;
        }
        double hp_until_lock = tower.hp - tower.locks * 75.0;
        bool reserve_burst = tick < 100 && tower.hp > 225 && distance(origin, tower.pos) < 25;
        bool duel_burst = engage && !early_volley && (!reserve_burst || pinned || threat || escort || burst_finish ||
            (chosen && chosen->hp > 24 && chosen->hp <= 48));
        bool burst = tank.role == "assault" && tank.skill_ready && fire && tank.reload <= 1 &&
            (gate ? gate->hp > 24 : engage ? duel_burst : hp_until_lock > 16.0);
        result["skill"] = Json(shield || burst);
        if (shot.impact && tower_available && !engage && !gate && fire && can_release && !tank.burst) {
            const double damage = heavy ? mortar_damage_at(distance(shot.aim, tower.pos)) :
                tank.role == "assault" ? 16.0 : 10.0;
            tower_offers.push_back({tank.id, shot.impact, reload_cycle, damage, burst});
        }
        result["boost"] = Json(boost);
        result["use_item"] = Json(tank.carried == "thermal" ||
            (tank.carried == "guard" && ((chosen && nearest < 8) || !shots.empty() || !artillery.empty())));
        if (heavy && tank.reload_known && can_release && fire) {
            const double range = clamp(gap, 1.0, 9.0);
            const Vec landing = origin + Vec{std::cos(aim), std::sin(aim)} * range;
            const int flight = std::max(5, int(std::ceil(range / 0.9)));
            planned_flights[tank.id] = {landing, tick + 1 + flight};
        }
        return Json(result);
    }

    void schedule_tower_shots(picojson::array& actions) {
        if (tower_offers.empty()) return;
        const Tower& tower = towers[1-side];
        const int full = (1 << tower_offers.size()) - 1;
        int selected = full;
        // Near a lock, compare firing now with saving a loaded round for the first
        // vulnerable tick. Already airborne shots arrive even if their shooter turns away.
        if (tower.locks > 0 && tower.hp - tower.locks * 75.0 <= 58 && tower.shield < 12) {
            constexpr int horizon = 54;
            double best = -INF;
            for (int mask = full; mask >= 0; --mask) {
                std::array<double, horizon + 1> hits{};
                for (const TowerRound& round : tower_rounds) {
                    int at = round.arrival - tick;
                    if (at > 0 && at <= horizon) hits[at] += round.damage;
                }
                bool can_lock = false;
                double before = 0;
                for (size_t i = 0; i < tower_offers.size(); ++i) {
                    if (!(mask & (1 << i))) continue;
                    const TowerOffer& o = tower_offers[i];
                    hits[o.arrival] += o.damage;
                    if (o.burst) hits[o.arrival + 3] += o.damage;
                }
                int unlock = 0;
                for (int t = std::max(1, tower.shield); t <= 15; ++t) {
                    before += hits[t];
                    if (before >= tower.hp - tower.locks * 75.0 - 0.001) {
                        unlock = t + 30;
                        can_lock = true;
                        break;
                    }
                }
                if (!can_lock) continue;
                for (size_t i = 0; i < tower_offers.size(); ++i) {
                    const TowerOffer& o = tower_offers[i];
                    bool fired = (mask & (1 << i)) != 0;
                    int due = fired ? std::max(unlock, o.arrival + o.reload + (o.burst ? 3 : 0)) : unlock;
                    if (due <= horizon) hits[due] += o.damage;
                    if (!fired && o.burst && due+3 <= horizon) hits[due+3] += o.damage;
                    due += o.reload + (!fired && o.burst ? 3 : 0);
                    if (due <= horizon) hits[due] += o.damage;
                }
                double hp = tower.hp, score = 0;
                int locks = tower.locks, shield = tower.shield;
                for (int t = 1; t <= horizon; ++t) {
                    if (t >= shield && hits[t] > 0) {
                        hp = std::max(0.0, hp - hits[t]);
                        if (locks && hp <= locks * 75) {
                            hp = locks * 75.0;
                            --locks;
                            shield = t + 30;
                        }
                    }
                    score += tower.hp - hp;
                }
                if (score > best + 0.001) { best = score; selected = mask; }
            }
        }
        for (size_t i = 0; i < tower_offers.size(); ++i) {
            const TowerOffer& o = tower_offers[i];
            if (selected & (1 << i)) {
                tower_rounds.push_back({tick + o.arrival, o.damage});
                if (o.burst) tower_rounds.push_back({tick + o.arrival + 3, o.damage});
            } else {
                for (Json& act : actions) if (int(number(act, "id")) == o.tank_id) {
                    act.get<picojson::object>()["fire"] = Json(false);
                    if (o.burst) act.get<picojson::object>()["skill"] = Json(false);
                }
            }
        }
    }

public:
    Json decide(const Json& message) {
        const Json& state = member(message, "state");
        if (int(number(state, "tick")) < previous_tick) *this = Bot{};
        side = int(number(message, "side"));
        if (side != 0 && side != 1) side = 0;
        planned_flights.clear();
        const Json& map = member(message, "map");
        if (map.is<picojson::object>()) read_map(map);
        read_state(state);
        for (const Tank& tank : allies) check_hidden_blocker(tank);
        ScoutCover chase;
        Vec grass_entry;
        bool finding_contact = false;
        Vec scout_lane;
        bool joining_volley = false;
        bool scout_siege = false;
        const Tank* siege_assault = nullptr;
        for (const Tank& ally : allies)
            if (ally.role == "assault") siege_assault = &ally;
        const bool home_tower_is_urgent = estimated_time(side) + 1.0 < estimated_time(1 - side);
        for (const Tank& tank : allies) {
            if (tank.role != "scout") continue;
            ScoutCover escort = plan_scout_cover(tank);
            if (escort.target && siege_assault && rescue_assault(tank, *siege_assault, escort)) {
                chase = escort;
                continue;
            }
            bool attacker_under_pressure = false;
            if (escort.target && siege_assault && !home_tower_is_urgent) {
                const double gap = distance(escort.target->pos, siege_assault->pos);
                attacker_under_pressure = gap <= 4.2 &&
                    clear_shot(escort.target->pos, siege_assault->pos) &&
                    distance(tank.pos, escort.waypoint) <= 4.0;
            }
            chase = attacker_under_pressure ? escort : intercept_sieger(tank);
            if (!chase.target) chase = escort;
            Vec station = tank.pos;
            const TowerShot shot = plan_tower_shot(tank.pos, false, true);
            double tower_hit = INF;
            if (shot.impact) tower_hit = tower_hit_time(tank, tank.pos, shot, 0.0);
            else if (nearby_firing_lane(tank, station, &tower_hit)) {
                const TowerShot at_station = plan_tower_shot(station, false, true);
                tower_hit = tower_hit_time(tank, station, at_station, distance(tank.pos, station));
            }
            if (scout_interception_pays(tank, chase, siege_assault, tower_hit)) continue;
            if (tower_hit == INF && tank.hp > 24 && recover_contact(tank, grass_entry)) {
                finding_contact = true;
                chase = {};
                continue;
            }
            scout_siege = true;
            chase = {};
            if (!shot.impact && tower_hit < INF) {
                scout_lane = station;
                joining_volley = true;
            }
        }
        // Scouting and volley setup must not suppress a separate interception of attackers near our tower.
        const Defense defense = plan_defense();
        std::vector<Vec> assigned;
        picojson::array actions;
        for (const Tank& tank : allies) {
            const Tank* threat = tank.id == defense.defender_id ? defense.target : nullptr;
            bool defend = threat != nullptr;
            const bool assault = tank.role == "assault";
            const bool needs_lane = !defend && !plan_tower_shot(tank.pos, tank.role == "heavy", true).impact;
            if (assault && (!needs_lane || assault_progress_tick < 0 ||
                            distance(tank.pos, assault_progress_pos) >= 1.25)) {
                assault_progress_pos = tank.pos;
                assault_progress_tick = tick;
            }
            // A runner can reach the last passable cell before a gate while the intended
            // opener has already committed to the tower. Route around the failed approach.
            const bool circling = assault && tick - assault_progress_tick >= 18;
            const Tank* pursuer = assault && needs_lane ? siege_pursuer(tank) : nullptr;
            const auto last_waypoint = waypoints.find(tank.id);
            const bool pinned_route = pursuer && pursuer->role != "heavy" &&
                (stalled_ticks[tank.id] >= 4 ||
                 (last_waypoint != waypoints.end() && enemy_blocks_path(tank, last_waypoint->second)));
            if (needs_lane && (stalled_ticks[tank.id] >= 9 || circling || pinned_route) &&
                tick >= bypass_until[tank.id]) {
                bypass_point[tank.id] = tank.pos;
                bypass_until[tank.id] = tick + 48;
                path_ticks.erase(tank.id);
                if (assault) {
                    assault_route = nullptr;
                    approach_plan.erase(tank.id);
                }
            }
            const bool rerouting = needs_lane && tick < bypass_until[tank.id];
            const bool rerouting_assault = assault && rerouting;
            if (rerouting || !needs_lane || tick >= 128 || tank.hp <= 48 || towers[1 - side].locks < 3) {
                opening_cursor[tank.id] = -1;
                opening_plan.erase(tank.id);
            }
            Vec escape_goal;
            bool escaping = !defend && emergency_escape(tank, escape_goal);
            bool was_escaping = close_escape_active[tank.id];
            const bool rushing_final_tower = !defend && !escaping && !needs_lane && !towers[1 - side].locks;
            const bool heavy = tank.role == "heavy";
            bool refresh = !path_ticks.count(tank.id) || tick - path_ticks[tank.id] >= 5 ||
                path_defending[tank.id] != defend || distance(tank.pos, waypoints[tank.id]) < 0.35 ||
                escaping != was_escaping || (rushing_final_tower && tank.reload >= (heavy ? 34 : 14)) ||
                (escaping && distance(tank.pos, waypoints[tank.id]) < 0.35);
            if (refresh) {
                Vec point;
                const bool finishing = rushing_final_tower && (heavy
                    ? stage_mortar_finish(tank, point)
                    : stage_direct_volley(tank, point) || advance_on_tower(tank, assigned, point));
                const bool leave_wall = rerouting_assault && !escaping &&
                    distance(tank.pos, bypass_point.at(tank.id)) < 1.25 && clear_wall_contact(tank, point);
                const bool replay_route = !defend && !escaping && !rerouting && !finishing;
                opening_plan.erase(tank.id);
                const bool team_lane = replay_route && needs_lane && (heavy || assault) &&
                    coordinated_opening(tank, point);
                Vec recorded_lane;
                double recorded_hit = INF, nearby_hit = INF;
                const bool recorded_assault = !team_lane && assault && needs_lane && replay_route &&
                    approach_assault_lane(tank, recorded_lane, recorded_hit);
                // Take an open lane that reaches the tower sooner than the replay
                // route. Retain a sheltered replay route if it can fire earlier.
                const bool nearby_assault = !team_lane && assault && needs_lane && !escaping && !leave_wall &&
                    nearby_firing_lane(tank, point, &nearby_hit) && nearby_hit <= recorded_hit;
                const bool assault_lane = nearby_assault || recorded_assault;
                if (recorded_assault && !nearby_assault) point = recorded_lane;
                const bool station = !team_lane && !assault_lane && replay_route && volley_position(tank, point);
                const bool mortar_lane = !team_lane && !station && !assault_lane && !defend && !escaping && tank.role == "heavy" &&
                    nearby_firing_lane(tank, point);
                const bool coordinated = team_lane || (tank.role == "scout" && !station && needs_lane &&
                    replay_route && coordinated_opening(tank, point));
                bool following = !station && !mortar_lane && !assault_lane && !coordinated && replay_route &&
                    follow_approach(tank, point);
                if (following && tank.role == "heavy") {
                    if (enemy_blocks_path(tank, point)) following = false;
                    for (const Tank& enemy : enemies) {
                        if (tank_incoming_risk(enemy, point, 6) > 1.0) {
                            following = false;
                            break;
                        }
                    }
                }
                Vec screen;
                if (!scout_siege && !escaping && tank.role == "scout" && !defend &&
                    !plan_tower_shot(tank.pos, false, true).impact) screen = scout_screen(tank, assigned);
                auto& gates = route_covers[tank.id];
                if (escaping) {
                    waypoints[tank.id] = escape_goal;
                    gates.clear();
                } else if (finishing || leave_wall || station || mortar_lane || assault_lane) {
                    waypoints[tank.id] = point;
                    gates.clear();
                } else if (coordinated) {
                    waypoints[tank.id] = point;
                    gates.clear();
                    const SiegeOpening& plan = *opening_plan.at(tank.id);
                    for (int i = opening_cursor[tank.id]; i + 1 < plan.count; ++i) {
                        Vec a = map_lane_point(plan.points[i]);
                        Vec b = map_lane_point(plan.points[i + 1]);
                        for (size_t k = 0; k < covers.size(); ++k) {
                            if (segment_intersects(a, b, covers[k].rect) &&
                                std::find(gates.begin(), gates.end(), int(k)) == gates.end())
                                gates.push_back(int(k));
                        }
                    }
                } else if (screen.length() > 0) {
                    waypoints[tank.id] = screen;
                    gates.clear();
                } else if (!defend && (stage_direct_volley(tank, point) ||
                                       nearby_firing_lane(tank, point) ||
                                       advance_on_tower(tank, assigned, point))) {
                    waypoints[tank.id] = point;
                    gates.clear();
                } else if (following && clear_path(tank.pos, point)) {
                    waypoints[tank.id] = point;
                    if (covers.empty()) gates.clear();
                    else route(tank, nullptr, assigned, gates, nullptr);
                } else {
                    waypoints[tank.id] = route(tank, threat, assigned, gates, following ? &point : nullptr);
                }
                path_ticks[tank.id] = tick;
                path_defending[tank.id] = defend;
                close_escape_active[tank.id] = escaping;
            }
            assigned.push_back(waypoints[tank.id]);
        }
        for (const Tank& tank : allies) {
            const Tank* threat = tank.id == defense.defender_id ? defense.target : nullptr;
            const bool scout = !threat && tank.role == "scout";
            const Tank* target = scout ? chase.target : nullptr;
            Vec goal = target ? chase.waypoint : waypoints[tank.id];
            if (scout && finding_contact) goal = grass_entry;
            else if (scout && joining_volley) goal = scout_lane;
            else if (scout && !target) scout_approach(tank, goal);
            actions.push_back(action(tank, threat, goal, target, scout && scout_siege));
        }
        schedule_tower_shots(actions);
        for (const Json& value : actions) {
            if (!boolean(value, "fire")) continue;
            auto planned = planned_flights.find(int(number(value, "id")));
            if (planned != planned_flights.end()) friendly_flights.push_back(planned->second);
        }
        picojson::object reply;
        reply["type"] = Json(std::string("action"));
        reply["frame"] = Json(number(message, "frame"));
        reply["actions"] = Json(actions);
        return Json(reply);
    }
};

int run() {
    Bot bot;
    std::string line;
    while (std::getline(std::cin, line)) {
        Json input;
        std::string error = picojson::parse(input, line);
        if (!error.empty() || !input.is<picojson::object>()) continue;
        std::cout << bot.decide(input).serialize() << std::endl;
    }
    return 0;
}

}  // namespace zcy
#endif
