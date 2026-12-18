#pragma once

#include "../bot.hpp"

namespace zcy {

inline Json Bot::decide(const Json& message) {
    const Json& state = member(message, "state");
    if (int(number(state, "tick")) < previous_tick) *this = Bot{};
    side = int(number(message, "side"));
    if (side != 0 && side != 1) side = 0;
    planned_flights.clear();
    const Json& map = member(message, "map");
    if (map.is<picojson::object>()) read_map(map);
    read_state(state);
    plan_gate_entry();
    for (const Tank& tank : allies) check_hidden_blocker(tank);
    ScoutCover chase;
    Vec grass_entry;
    bool finding_contact = false;
    Vec scout_lane;
    bool joining_volley = false;
    bool phase_priority = false;
    const Tank* siege_assault = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "assault") siege_assault = &ally;
    const bool home_tower_is_urgent = estimated_time(side) + 1.0 < estimated_time(1 - side);
    counterattack = false;
    for (const Tank& tank : allies) {
        if (tank.role != "scout") continue;
        if (reinforce_siege(tank, scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        chase=intercept_top_exit(tank);
        if (chase.target) break;
        // On the storage map the scout can still see the runner's
        // pursuer across the top strip. Don't turn back into the home
        // passage until our runner is clear or the enemy has withdrawn.
        if (side==0 && field_name==u8"拓竹·线材料仓" && tick>=44 && tick<127 &&
            tank.pos.y<8. && tank.hp>48 && siege_assault &&
            siege_assault->pos.y<8. && siege_assault->hp>16 &&
            !incoming_mortar_targets(tank,6)) {
            // Mark the high runner before it can turn down behind our
            // escort. The other scout cannot be damaged during its shield.
            for (const Tank& rival:enemies) {
                if (rival.role!="assault" || rival.pos.y>5.3 || rival.pos.x>23. ||
                    rival.pos.x<13. || distance(tank.pos,rival.pos)>9.5 ||
                    !std::any_of(enemies.begin(),enemies.end(),[](const Tank& foe) {
                        return foe.role=="scout" && foe.pos.y<8.1;
                    })) continue;
                const Vec point{std::clamp(rival.pos.x,15.55,20.45),5.04};
                if (!clear_path(tank.pos,point)) continue;
                chase={&rival,point};
                break;
            }
            if (chase.target) break;
            for (const Tank& rival:enemies) {
                if (rival.role!="scout" || rival.pos.y>8. || rival.pos.x<tank.pos.x ||
                    distance(rival.pos,siege_assault->pos)>4.2 ||
                    distance(rival.pos,tank.pos)>8.) continue;
                Vec point= rival.pos+Vec{-.85,0.};
                if (!clear_path(tank.pos,point)) point={rival.pos.x-.85,6.91};
                if (!clear_path(tank.pos,point)) continue;
                chase={&rival,point};
                break;
            }
            if (chase.target) break;
        }
        if (take_open_bridge(tank,scout_lane) ||
            support_far_pair(tank,scout_lane) ||
            moon_outer_shot(tank,siege_assault,scout_lane) ||
            scout_gate_exit(tank,scout_lane)) {
            joining_volley=phase_priority=true;
            break;
        }
        chase=finish_home_mortar(tank);
        if (chase.target) break;
        chase=block_bend(tank);
        if (chase.target) break;
        if (screen_grass_burst(tank,grass_entry,chase)) {
            finding_contact=!chase.target;
            break;
        }
        if (cover_bridge(tank,grass_entry,chase)) {
            finding_contact=!chase.target;
            break;
        }
        chase=hold_narrow_gap(tank);
        if (chase.target) break;
        if (cross_grove(tank,siege_assault,grass_entry,chase)) {
            finding_contact=!chase.target;
            break;
        }
        if (roof_intercept(tank,grass_entry,chase)) {
            finding_contact = !chase.target;
            break;
        }
        if (scout_outer_shot(tank,scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        if (finish_with_heavy(tank, siege_assault, scout_lane)) {
            siege_pair_tick = tick;
            joining_volley = phase_priority = true;
            break;
        }
        // Several losses show the runner being followed by a loaded scout
        // through its approach. Let our scout peel that hunter as soon as
        // contact threatens the runner, ahead of routine interception work.
        // The assault and heavy keep their siege assignments. plan_scout_cover
        // still rejects diversions that cannot reach a useful firing position.
        bool runner_hunted = false;
        // Do not drop a live interception to chase a distant marker,
        // especially when a single round can remove the runner first.
        const bool screening_attacker = std::any_of(enemies.begin(),enemies.end(),
            [&](const Tank& e) {
                return e.role!="scout" && distance(e.pos,tank.pos)<5.0 &&
                    (e.role=="heavy" || clear_shot(tank.pos,e.pos));
            });
        if (siege_assault && siege_assault->hp > 16 && siege_assault->hp <= 92 &&
            !screening_attacker && !home_tower_is_urgent && !paired_gate.active &&
            !plan_tower_shot(tank.pos,false,true).impact) {
            for (const Tank& foe : enemies) {
                if (foe.role != "scout" || foe.shielded ||
                    distance(foe.pos, siege_assault->pos) > 4.8 ||
                    !clear_shot(foe.pos, siege_assault->pos)) continue;
                if (threatens_sieger(foe, *siege_assault) ||
                    distance(foe.pos, siege_assault->pos) <= 2.5) {
                    runner_hunted = true;
                    break;
                }
            }
        }
        if (runner_hunted) {
            ScoutCover cover = plan_scout_cover(tank);
            if (cover.target && cover.target->role=="scout" &&
                distance(cover.target->pos, siege_assault->pos) <= 4.8 &&
                distance(tank.pos, cover.waypoint) <= 7.0 &&
                (cover.target->reload_known && cover.target->reload*0.25 >=
                    distance(tank.pos,cover.waypoint)) &&
                clear_path(tank.pos,cover.waypoint)) {
                chase = cover;
                break;
            }
        }
        if (restore_scout_pressure(tank, scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        if (tick<=rim_until && tick-rim_tick<=2 &&
            open_station_lane(tank,siege_assault,scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        if (release_idle_scout(tank,scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        if (reserve_phase_finish(tank, scout_lane) ||
            complete_pair_phase(tank,siege_assault,scout_lane)) {
            finish_lane_tick = tick;
            joining_volley = phase_priority = true;
            break;
        }
        chase = close_on_wounded(tank);
        if (chase.target) break;
        chase = intercept_column(tank);
        if (chase.target) break;
        if (open_station_lane(tank,siege_assault,scout_lane) ||
            keep_siege_lane(tank,siege_assault,scout_lane) ||
            join_open_attack(tank,siege_assault,scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        chase = press_heavy(tank);
        if (chase.target) break;
        if (contest_strip(tank,siege_assault,grass_entry,chase) ||
            guard_strip_exit(tank,siege_assault,grass_entry,chase)) {
            finding_contact = !chase.target;
            break;
        }
        chase = cross_partition(tank);
        if (chase.target) break;
        chase = finish_in_grass(tank);
        if (chase.target) break;
        chase = guard_last_heavy(tank);
        if (chase.target) break;
        if (join_lone_heavy(tank,state)) {
            counterattack = joining_volley = phase_priority = true;
            break;
        }
        chase = second_mark(tank,state);
        if (chase.target) break;
        if (clear_grass_edge(tank, grass_entry) || follow_grass_exit(tank, grass_entry)) {
            finding_contact = true;
            break;
        }
        chase = pin_runner(tank);
        if (chase.target) break;
        chase = finish_runner(tank);
        if (chase.target) break;
        chase = shadow_turn(tank);
        if (chase.target) break;
        if (pressure_open_wing(tank)) {
            counterattack = joining_volley = phase_priority = true;
            break;
        }
        if (switch_lane(tank, grass_entry, chase) ||
            return_to_runner(tank, grass_entry, chase)) {
            finding_contact = !chase.target;
            break;
        }
        if (sweep_fork(tank, grass_entry, chase)) {
             finding_contact = !chase.target;
             break;
         }
         chase = mark_split_heavy(tank);
        if (chase.target) break;
        if (replace_early_loss(tank, siege_assault) || release_scout(tank)) {
            counterattack = true;
            joining_volley = phase_priority = true;
            break;
        }
        if (scout_can_end_phase(tank, scout_lane) ||
            scout_replaces_runner(tank, siege_assault, scout_lane)) {
            joining_volley = phase_priority = true;
            break;
        }
        finding_contact = recover_contact(tank, grass_entry);
        if (finding_contact) break;
        chase = cut_runner(tank);
        if (!chase.target && team_lane) chase = maintain_mark(tank);
        if (chase.target) break;
        chase = meet_center(tank);
        if (chase.target) break;
        if (cross_to_runner(tank, grass_entry, chase)) {
            finding_contact = !chase.target;
            break;
        }
        const ScoutCover escort = plan_scout_cover(tank);
        bool attacker_under_pressure = false;
        if (escort.target && siege_assault && !home_tower_is_urgent) {
            const double gap = distance(escort.target->pos, siege_assault->pos);
            attacker_under_pressure = gap <= 4.2 &&
                clear_shot(escort.target->pos, siege_assault->pos) &&
                distance(tank.pos, escort.waypoint) <= 4.0;
        }
        chase = attacker_under_pressure ? escort : intercept_sieger(tank);
        if (!chase.target) chase = escort;
        // In a split opening, do not spend a full tower phase chasing an
        // undamaged heavy across the other lane. Keep a live assault mark.
        if (policy != MapPolicy::Direct && tick >= 36 && tick <= 135 && towers[1-side].locks >= 2 &&
            (!chase.target || (chase.target->role == "heavy" && chase.target->hp > 48 &&
                               distance(tank.pos, chase.target->pos) > 2.2))) {
            const TowerShot shot = plan_tower_shot(tank.pos, false, true);
            double due = INF;
            if (shot.impact) {
                scout_lane = tank.pos;
                joining_volley = true;
            } else if (nearby_firing_lane(tank, scout_lane, &due) && due <= 34) {
                joining_volley = true;
            }
            if (joining_volley) chase = {};
        }
    }
    const Defense defense = chase.target || finding_contact || joining_volley ? Defense{} : plan_defense();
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
        const bool rerouting_assault = assault && needs_lane && tick < bypass_until[tank.id];
        Vec escape_goal;
        bool escaping = !defend && emergency_escape(tank, escape_goal);
        bool was_escaping = close_escape_active[tank.id];
        const bool rushing_final_tower = !defend && !escaping && !needs_lane &&
            tank.role != "heavy" && !towers[1 - side].locks;
        bool refresh = !path_ticks.count(tank.id) || tick - path_ticks[tank.id] >= 5 ||
            path_defending[tank.id] != defend || distance(tank.pos, waypoints[tank.id]) < 0.35 ||
            escaping != was_escaping || (rushing_final_tower && tank.reload >= 14) ||
            (escaping && distance(tank.pos, waypoints[tank.id]) < 0.35);
        if (refresh) {
            Vec point;
            const bool finishing = rushing_final_tower && (stage_direct_volley(tank, point) ||
                advance_on_tower(tank, assigned, point));
            const bool leave_wall = rerouting_assault && !escaping &&
                distance(tank.pos, bypass_point.at(tank.id)) < 1.25 && clear_wall_contact(tank, point);
            const bool replay_route = !defend && !escaping && !rerouting_assault && !finishing;
            Vec recorded_lane;
            double recorded_hit = INF, nearby_hit = INF;
            const bool recorded_assault = assault && needs_lane && replay_route &&
                approach_assault_lane(tank, recorded_lane, recorded_hit);
            // Take an open lane that reaches the tower sooner than the replay
            // route. Retain a sheltered replay route if it can fire earlier.
            const bool nearby_assault = assault && needs_lane && !escaping && !leave_wall &&
                nearby_firing_lane(tank, point, &nearby_hit) && nearby_hit <= recorded_hit;
            const bool assault_lane = nearby_assault || recorded_assault;
            if (recorded_assault && !nearby_assault) point = recorded_lane;
            const bool station = !assault_lane && replay_route && volley_position(tank, point);
            const bool mortar_lane = !station && !assault_lane && !defend && !escaping && tank.role == "heavy" &&
                nearby_firing_lane(tank, point);
            bool coordinated = !station && !mortar_lane && !assault_lane && replay_route &&
                coordinated_opening(tank, point);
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
            if (!escaping && tank.role == "scout" && !defend &&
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
                if (covers.empty()) gates.clear();
                else route(tank, nullptr, assigned, gates, nullptr);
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
        if (scout && counterattack) {
            scout_lane = goal;
            if (!plan_tower_shot(tank.pos, false, true).impact) {
                double due = INF;
                if (!nearby_firing_lane(tank, scout_lane, &due))
                    scout_lane = route(tank, nullptr, assigned, route_covers[tank.id], nullptr);
            }
        }
        if (scout && finding_contact) goal = grass_entry;
        else if (scout && joining_volley) goal = scout_lane;
        else if (!target && !threat && !close_escape_active[tank.id] &&
                 team_approach(tank, goal)) {
            route_covers[tank.id].clear();
        } else if (scout && !target) scout_approach(tank, goal);
        actions.push_back(action(tank, threat, goal, target, scout && phase_priority));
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

}  // namespace zcy
