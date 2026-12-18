#pragma once

#include "../bot.hpp"

namespace zcy {

inline void Bot::read_map(const Json& map) {
    field_name = string(map, "name");
    policy = map_policy(field_name);
    team_lane = nullptr;
    for (const TeamLane& lane : team_lanes) {
        if (lane.side == side && field_name == lane.field) { team_lane = &lane; break; }
    }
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
    pocket_exit.clear();
    path_ticks.clear();
    bypass_until.clear();
    bypass_point.clear();
    committed_escape.clear();
}

inline void Bot::read_state(const Json& state) {
    tick = int(number(state, "tick"));
    if (tick > burst_target.until) burst_target = {};
    tower_rounds.erase(std::remove_if(tower_rounds.begin(), tower_rounds.end(),
        [this](const TowerRound& shot) { return shot.arrival <= tick; }), tower_rounds.end());
    tower_offers.clear();
    allies.clear();
    enemies.clear();
    shots.clear();
    artillery.clear();
    lane_packs.clear();
    for (const Json& drop : array(member(state,"items")))
        if (item(drop,2).is<std::string>() && item(drop,2).get<std::string>() == "repair")
            lane_packs.push_back({number(item(drop,0)),number(item(drop,1))});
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
            if (owner != side && loss > 0) last_tower_hit = tick;
            double decay = std::exp(-elapsed / 5.0);
            damage_rate[owner] = damage_rate[owner] * decay + (loss / elapsed) * (1 - decay);
        }
    }
    previous_tick = tick;
    for (int owner = 0; owner < 2; ++owner) previous_hp[owner] = towers[owner].hp;
    if (pocket_exit.empty()) find_heavy_pockets();

    for (const Json& value : array(member(state, "tanks"))) {
        Tank tank;
        tank.id = int(number(value, "id", -1));
        tank.side = int(number(value, "side", -1));
        tank.role = string(value, "role");
        tank.pos = position(value);
        tank.hp = number(value, "hp");
        tank.shield_hp = number(value, "shield_hp");
        tank.shielded = boolean(value, "shield");
        const Json& reload = member(value, "reload");
        tank.reload_known = reload.is<double>();
        tank.reload = int(number(reload));
        tank.burst = int(number(member(value, "effects"), "burst"));
        tank.heading = number(value, "heading") * PI / 180;
        tank.turret = number(value, "turret_heading") * PI / 180;
        tank.speed = number(value, "move_speed", 2.5);
        tank.boost_cooldown = int(number(value, "boost_cooldown", 2));
        tank.skill_ready = boolean(value, "skill_ready");
        tank.skill_cooldown = int(number(value, "skill_cooldown", 999));
        tank.carried = string(value, "item");
        if (tank.id < 0 || tank.hp <= 0) {
            if (tank.id >= 0 && tank.id == burst_target.enemy) burst_target = {};
            continue;
        }
        History& old = history[tank.id];
        int age = tick - old.tick;
        if (tank.side == side) {
            if (tank.role == "assault") {
                if (bridge_last_tick != tick-1) bridge_sample_count = 0;
                bridge_positions[tick % 7] = tank.pos;
                bridge_last_tick = tick;
                ++bridge_sample_count;
            }
            if (age > 0 && age <= 2 && distance(tank.pos, old.pos) < 0.035)
                ++stalled_ticks[tank.id];
            else
                stalled_ticks[tank.id] = 0;
        }
        if (age > 0 && age <= 3) {
            Vec observed = (tank.pos - old.pos) * (1.0 / age);
            if (observed.length() <= 0.5) {
                tank.reversed = age == 1 && dot(observed,old.velocity) < -.012;
                tank.velocity = tank.reversed ? observed : old.velocity * 0.35 + observed * 0.65;
            }
        }
        if (tank.side == side && stalled_ticks[tank.id] >= 6 &&
            !plan_tower_shot(tank.pos, tank.role == "heavy", false).impact)
            race_push_until[tank.id] = tick + 28;
        old = {tank.pos, tank.velocity, tick};
        if (tank.side != side) last_seen_enemy[tank.id] = old;
        if (tank.id == burst_target.enemy) {
            burst_target.observed = tank;
            burst_target.seen = tick;
        }
        if (tank.side != side && tank.role == "assault") {
            crossing_runner = !tank.shielded && age == 1 && !tank.reversed ? old : History{};
            // Record the observation even if a high-priority finish
            // prevents this turn from reaching second_mark().
            marked_assault_tick = tick;
            marked_assault_pos = tank.pos;
            second_mark_until = -1;
        }
        (tank.side == side ? allies : enemies).push_back(tank);
    }
    // Only team-visible knockouts can cancel a hidden target. Effects expose
    // team and position, so require a short, physically reachable match.
    if (burst_target.enemy >= 0 && tick-burst_target.seen <= 3) {
        for (const Json& effect : array(member(state,"fx"))) {
            if (!item(effect,0).is<std::string>() ||
                item(effect,0).get<std::string>() != "kill" ||
                int(number(item(effect,1),side)) == side) continue;
            const Vec point{number(item(effect,2)),number(item(effect,3))};
            if (distance(point,burst_target.observed.pos) <=
                .1 + .37*std::max(0,tick-burst_target.seen)) {
                burst_target = {};
                break;
            }
        }
    }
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

