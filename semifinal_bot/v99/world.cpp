#include "bot.hpp"

namespace zcy {

#include "data/volley_stations.hpp"

bool Bot::free_point(Vec point, double radius) const {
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

bool Bot::clear_path(Vec a, Vec b) const {
    int steps = std::max(1, int(std::ceil(distance(a, b) / 0.2)));
    for (int i = 1; i <= steps; ++i)
        if (!free_point(a + (b - a) * (double(i) / steps))) return false;
    return true;
}

Vec Bot::drive_position(Vec start, Vec delta) const {
    Vec end = start + delta;
    if (clear_path(start, end)) return end;
    Vec slide{end.x, start.y};
    if (clear_path(start, slide)) return slide;
    slide = {start.x, end.y};
    return clear_path(start, slide) ? slide : start;
}

double Bot::next_move_speed(const Tank& tank, bool boost) const {
    if (boost && tank.boost_cooldown <= 1) return 3.625;
    return std::max(2.5, tank.speed - 0.05625);
}

bool Bot::clear_shot(Vec a, Vec b, double margin) const {
    for (const Rect& wall : walls) {
        Rect bounds{wall.x - margin, wall.y - margin,
                    wall.w + 2 * margin, wall.h + 2 * margin};
        if (segment_intersects(a, b, bounds)) return false;
    }
    return true;
}

bool Bot::resource_blocks(Vec origin, Vec contact, double margin) const {
    // The engine tests the segment inside the muzzle offset before spawning a shot.
    for (Vec station : active_resources)
        if (segment_distance(origin - station, contact - station) <= 0.72 + margin) return true;
    return false;
}

void Bot::read_map(const Json& map) {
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

void Bot::update_enemy_reload(const Json& state) {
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

void Bot::read_state(const Json& state) {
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

}  // namespace zcy
