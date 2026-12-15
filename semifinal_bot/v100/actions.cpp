#include "bot.hpp"

namespace zcy {

#include "data/siege_openings.hpp"

Json Bot::action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target, bool scout_siege) {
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
    // A shot that can finish the unshielded tower this frame decides the
    // round. Do not spend it on a nearby target or a pursuit probe.
    const Vec tower_ray = shot.aim - origin;
    const double tower_damage = heavy ? mortar_damage_at(distance(shot.aim, tower.pos)) :
        tank.role == "assault" ? 16.0 : 10.0;
    const bool finish_tower_now = !tower.locks && tower_available && tank.reload <= 1 &&
        tower.hp <= tower_damage + 1e-6 && tower_ray.length() > 0.01 &&
        std::abs(angle_difference(std::atan2(tower_ray.y, tower_ray.x), tank.turret)) <= PI / 5 + 1e-5;
    if (finish_tower_now) {
        engage = false;
        gate = nullptr;
        target = shot.aim;
    }
    double gap = distance(origin, target);
    bool fire = finish_tower_now || probe_shot || gate || blocked_by_grass ||
        (engage ? duel.total_damage > 0 : tower_available);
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

void Bot::schedule_tower_shots(picojson::array& actions) {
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

Json Bot::decide(const Json& message) {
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
    const Tank* siege_heavy = nullptr;
    for (const Tank& ally : allies) {
        if (ally.role == "assault") siege_assault = &ally;
        if (ally.role == "heavy") siege_heavy = &ally;
    }
    const bool home_tower_is_urgent = estimated_time(side) + 1.0 < estimated_time(1 - side);
    for (const Tank& tank : allies) {
        if (tank.role != "scout") continue;
        ScoutCover escort = siege_assault ? plan_scout_cover(tank, *siege_assault) : ScoutCover{};
        if (escort.target && siege_assault && rescue_sieger(tank, *siege_assault, escort)) {
            chase = escort;
            continue;
        }
        // Protect a heavy already near the enemy tower if the scout can
        // arrive before its likely destruction. An imminent scout tower
        // volley and an urgent threat to our own tower take precedence.
        if (siege_heavy && siege_heavy->hp <= 64.0 && !home_tower_is_urgent &&
            distance(siege_heavy->pos, towers[1 - side].pos) <= 15.0) {
            const TowerShot direct = plan_tower_shot(tank.pos, false, true);
            const int next_tower_release = direct.impact ? std::max({1, tank.reload,
                towers[1 - side].shield - direct.impact + 1}) : 1000;
            if (next_tower_release > 8) {
                ScoutCover heavy_cover = plan_scout_cover(tank, *siege_heavy);
                if (heavy_cover.target && threatens_sieger(*heavy_cover.target, *siege_heavy) &&
                    rescue_sieger(tank, *siege_heavy, heavy_cover)) {
                    const Tank& attacker = *heavy_cover.target;
                    const double damage = attacker.role == "assault" ? 24.0 : 16.0;
                    const double ready = attacker.reload_known ? std::max(1, attacker.reload) : 1;
                    const double survival = ready + 15.0 *
                        std::max(0.0, std::ceil(siege_heavy->hp / damage) - 1.0);
                    const double travel = distance(tank.pos, heavy_cover.waypoint) * 10.0 / tank.speed;
                    if (travel <= std::min(12.0, survival)) {
                        chase = heavy_cover;
                        continue;
                    }
                }
            }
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
