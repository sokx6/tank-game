#pragma once

inline Json Bot::action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target,
            bool phase_priority) {
    const Tank* pursuer = threat ? nullptr : siege_pursuer(tank);
    const Tank* guard = threat ? nullptr : approaching_guard(tank);
    const Tank* pressure = guard ? guard : pursuer;
    const bool returning = !threat && !cover_target && (!pressure ||
        (tank.role == "assault" && tank.hp > 48 && pressure->role == "scout" &&
         distance(tank.pos,pressure->pos) > 1.7 && towers[1-side].hp <= 110)) &&
        finish_approach(tank,waypoint);
    const bool recovering = !returning && !threat && !cover_target && !close_escape_active[tank.id] &&
        recover_volley(tank, waypoint);
    const bool staging = !recovering && !threat && !cover_target &&
        (tank.role != "scout" || phase_priority) && cycle_station(tank, waypoint);
    // Once a scout has finished off the assault it often immediately
    // switches to our heavy. Spend the remaining reload behind a wall
    // instead of running into the open to shorten the flight.
    const bool evading = !recovering && !staging && !threat && pressure &&
        tank.role == "heavy" && tank.reload > 3 && pressure->role != "heavy" &&
        std::none_of(allies.begin(), allies.end(), [](const Tank& ally) {
            return ally.role == "assault" && ally.hp > 16;
        }) && reposition_mortar(tank, *pressure, waypoint);
    const bool advancing = returning || recovering || staging || evading || (!threat && !cover_target &&
        press_siege(tank, waypoint, phase_priority));
    if (returning || recovering || staging || evading) route_covers[tank.id].clear();
    if (!advancing && tank.role == "heavy" && !threat && !advance_heavy(tank, waypoint) && pressure)
        reposition_mortar(tank, *pressure, waypoint);
    const Tank* screened = nullptr;
    const bool pin = tank.role == "scout" && cover_target && pin_tick == tick;
    if (!pin && tank.role == "scout" && cover_target &&
        screen_assault(tank, *cover_target, waypoint))
        screened = cover_target;
    Vec escape_goal;
    if (!advancing && !threat && tank.role == "assault" && rejoin_lane(tank, escape_goal))
        waypoint = escape_goal;
    else if (!advancing && !threat && tank.role == "assault" && pressure && pass_screen(tank,*pressure,escape_goal))
        waypoint = escape_goal;
    else if (!advancing && policy == MapPolicy::Bypass && !threat && tank.role == "assault" &&
        assault_escape_blocker(tank, waypoint, escape_goal))
        waypoint = escape_goal;
    if (!threat && tank.role == "assault" && tick < detour_until) {
        if (distance(tank.pos, hidden_detour) < 0.30 || !clear_path(tank.pos, hidden_detour) ||
            plan_tower_shot(tank.pos, false, true).impact) detour_until = -1;
        else waypoint = hidden_detour;
    }
    bool boost = boost_for_move(tank, waypoint, threat);
    if (staging) boost = false;
    const Tank* close_fire = pursuer && pursuer->role != "heavy" && tank.role == "assault" &&
        !plan_tower_shot(tank.pos, false, true).impact ? pursuer : nullptr;
    const bool leaving_spawn = tank.role == "scout" && tick < 12 && !threat && !cover_target &&
        enemies.empty() && distance(tank.pos, towers[side].pos) < 3.6;
    const Tank* moving_threat = tank.role != "scout" && pressure && pressure->role != "heavy"
        ? pressure : nullptr;
    Vec direction = (leaving_spawn || pin) ? (waypoint - tank.pos).unit() :
        movement(tank, waypoint, boost, moving_threat, screened);
    if ((returning || (tank.role == "scout" && (trail_step == tick || tick < idle_scout_until))) &&
        shots.empty() && artillery.empty()) {
        const Vec delta = waypoint - tank.pos;
        direction = delta.unit() * std::min(1., 10*delta.length()/next_move_speed(tank,boost));
    }
    if (recovering && shots.empty() && artillery.empty() && !pressure &&
        distance(waypoint, tank.pos) > .55)
        direction = (waypoint - tank.pos).unit();
    const bool direct_shot_imminent = moving_threat && moving_threat->reload_known &&
        moving_threat->reload <= 2 && distance(tank.pos, moving_threat->pos) < 4.2;
    const bool close_scout_dodge = tank.role == "assault" && std::any_of(
        enemies.begin(), enemies.end(), [&](const Tank& enemy) {
            return enemy.role == "scout" && enemy.hp > 0 &&
                distance(tank.pos, enemy.pos) <= 3.25;
        });
    if ((!threat || close_scout_dodge) && (!direct_shot_imminent || close_scout_dodge) &&
        tank.role != "scout" &&
        shots.empty() && artillery.empty())
        direction = escape_contact(tank, direction, boost);
    if (staging && shots.empty() && artillery.empty()) {
        const Vec delta = waypoint - tank.pos;
        const double stride = next_move_speed(tank, boost) * .1;
        direction = delta.unit() * std::min(1., delta.length()/stride);
    }
    if (tank.role == "heavy" && !threat && !staging && shots.empty() && artillery.empty()) {
        direction = pass_heavy(tank, direction, boost);
        direction = split_screen(tank, direction, boost);
        direction = reach_first_volley(tank, direction, boost);
        if (reaching_volley != tick) direction = slip_marker(tank, direction, boost);
    }
    if (corner_tick == tick && tank.role == "assault" && !threat && !pressure &&
        !staging && !recovering && shots.empty() && artillery.empty()) {
        const Vec bend = waypoint - tank.pos;
        direction = bend.unit() * std::min(1., 10*bend.length()/next_move_speed(tank, boost));
    }
    if (tank.role == "assault" && tick < detour_until && !threat &&
        shots.empty() && artillery.empty() && !pressure &&
        distance(waypoint, hidden_detour) < 0.01)
        direction = (hidden_detour - tank.pos).unit();
    if (tank.role == "assault" && !threat && !staging && !recovering &&
        shots.empty() && artillery.empty()) {
        direction = screened_crossing(tank, direction, boost);
        direction = slip_marker(tank, direction, boost);
        direction = slip_aim(tank, direction, boost);
    }
    const bool reentering = tank.role == "scout" && reentry_tick == tick;
    const bool edging = tank.role == "scout" && edge_step == tick;
    Vec gate_goal;
    const bool waiting_gate = !threat && tank.role == "heavy" && stage_gate(tank,gate_goal);
    if (waiting_gate) {
        boost = false;
        const Vec delta = gate_goal-tank.pos;
        direction = delta.unit()*std::min(1.,10.*delta.length()/next_move_speed(tank,false));
    }
    if (reentering || edging) {
        const Vec delta = (edging ? edge_goal : grass_reentry)-tank.pos;
        direction = delta.unit()*std::min(1.,10.*delta.length()/next_move_speed(tank,boost));
    }
    if (tank.role == "heavy" && !threat && !staging && !recovering && !waiting_gate &&
        !pass_outside_pocket(tank,direction,boost))
        direction = avoid_heavy_pocket(tank, direction, boost);
    if (tank.role == "heavy" && !threat && !staging && !recovering && !waiting_gate)
        direction = round_siege_corner(tank,direction,boost);
    if (tank.role == "assault" && !threat && !tank.burst) {
        direction = resume_bridge(tank,direction,boost);
        direction = bypass_intercept(tank,direction,boost);
        direction = open_final_lane(tank,direction,boost);
    }
    if (tank.role != "scout" && !threat && !waiting_gate && !lane_packs.empty() &&
        shots.empty() && artillery.empty())
        direction = lane_step(tank,direction,boost);
    // Once the assault hull has a clear lane to the enemy tower, keep the
    // waypoint chosen by the siege planner. The bridge, intercept, and lane
    // helpers above are useful for a real blocker, but they could otherwise
    // replace a valid attack lane with a defensive detour for several reload
    // cycles. Re-run the normal collision and incoming-fire scan without a
    // pursuer so the hull still sidesteps obstacles and projectiles while
    // continuing to make progress toward the tower.
    const bool assault_lane_commit = tank.role == "assault" && !threat &&
        !cover_target && !tank.burst && shots.empty() && artillery.empty() &&
        tank.hp > 40 && distance(tank.pos, towers[1-side].pos) > 13.55 &&
        (!pursuer || distance(tank.pos, pursuer->pos) > 2.4) &&
        (!moving_threat || !moving_threat->reload_known || moving_threat->reload > 2);
    if (assault_lane_commit) {
        const Vec lane_direction = movement(tank, waypoint, boost, nullptr, nullptr);
        if (lane_direction.length() > 0.1) direction = lane_direction;
    }
    if (tank.role == "scout" && !threat && !cover_target)
        final_pair(tank,direction,boost);
    // Route refinements above can overwrite the contact dodge selected earlier.
    // Reapply it at the end of movement planning when a scout is already on
    // the assault hull or is about to fire. Keep the tower target and firing
    // decision unchanged while opening one full step of separation.
    if (tank.role == "assault" && !tank.burst) {
        const Tank* close_scout = nullptr;
        double scout_gap = 3.25;
        for (const Tank& enemy : enemies) {
            const double gap = distance(tank.pos, enemy.pos);
            if (enemy.role == "scout" && enemy.hp > 0 && gap <= scout_gap) {
                close_scout = &enemy;
                scout_gap = gap;
            }
        }
        // A close scout is also the normal `threat` target.  The earlier
        // contact dodge is otherwise overwritten by duel movement whenever
        // threat is set, leaving the assault hull pinned in place while the
        // scout reloads and fires.  Keep a lateral escape step in that case,
        // then let the existing duel aim/fire code answer the contact.
        if (close_scout) {
            const Vec contact = escape_contact(tank, direction, boost);
            if (contact.length() > 0.1) direction = contact;
        }
    }
    double heading = tank.heading;
    Vec origin = drive_position(tank.pos, drive_step(direction, heading, next_move_speed(tank, boost)));
    for (const auto* group : {&allies, &enemies}) {
        for (const Tank& other : *group) {
            if (other.id != tank.id &&
                segment_distance(tank.pos - other.pos, origin - other.pos - other.velocity) < 0.76)
                origin = tank.pos;
        }
    }
    if (tank.role == "assault") assault_intent = {tank.pos, origin, tick};
    if (tank.role == "scout") scout_intent = {tank.pos, origin, tick};
    const Tower& tower = towers[1 - side];
    const bool heavy = tank.role == "heavy";
    const TowerShot shot = plan_tower_shot(origin, heavy, true, 1, &tank);
    Vec target = shot.impact ? shot.aim : tower.pos;
    const Tank* chosen = threat ? threat : cover_target ? cover_target : pursuer ? pursuer : select_enemy(tank);
    const Tank* contact_scout = nullptr;
    // Treat a scout closing inside this ring as a real firing threat. The
    // previous contact radius could leave the assault hull tracking the tower
    // while an enemy scout was already close enough to land the next round.
    double contact_scout_gap = 3.25;
    if (tank.role == "assault") {
        for (const Tank& enemy : enemies) {
            const double gap = distance(origin, enemy.pos);
            if (enemy.role == "scout" && enemy.hp > 0 && !enemy.shielded &&
                gap <= contact_scout_gap) {
                contact_scout = &enemy;
                contact_scout_gap = gap;
            }
        }
    }
    // Enemy reload is not always exposed in the strategy observation. At
    // point-blank range a loaded assault round should punish an unshielded
    // scout even when its reload state is unknown.
    const bool urgent_scout_contact = contact_scout != nullptr;
    if (urgent_scout_contact) chosen = contact_scout;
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
    // A non-shielded scout inside contact range is an immediate duel target,
    // even if its hidden reload state cannot be read. Keep tower priority at
    // normal ranges and punish the rush while moving out of contact.
    if (urgent_scout_contact) {
        const DuelShot counter = duel_shot(tank, origin, *contact_scout);
        if (counter.impact > 0 && counter.damage > 0) {
            duel = counter;
            escort = false;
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
    const bool selected_scout = chosen && chosen->role == "scout";
    const bool quick_elimination = chosen && !chosen->shielded && nearest < 4.0 &&
        duel.impact > 0 && duel.damage >= chosen->hp &&
        (tank.role != "assault" || !selected_scout || urgent_scout_contact);
    const bool burst_finish = close_fire && !escort && tank.skill_ready && duel.damage > 0 && nearest <= 2.2 &&
        close_fire->hp <= 2 * duel.damage && close_fire->reload > duel.impact + 3;
    const bool break_contact = urgent_scout_contact && duel.impact > 0 && duel.damage > 0;
    const bool break_pursuit = break_contact || (pursuer && !pursuer->shielded && duel.impact > 0 &&
        !(tank.role == "assault" && pursuer->role == "scout" && !urgent_scout_contact) &&
        (!shot.impact || tower.shield > shot.impact) &&
        (heavy || pinned || quick_elimination || burst_finish || enemy_blocks_path(tank, waypoint) ||
         (tank.role != "assault" && tank.hp <= 48)));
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
    if (heavy && reaching_volley == tick && !threat && !surrounded && !blocking_mortar)
        engage = false;
    if ((phase_priority || tank.burst || advancing) && tower_available && !threat && !break_contact) engage = false;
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
    if (waiting_gate) {
        gate = &covers.front();
        const Rect& panel = gate->rect;
        opening = {panel.x+.5*panel.w,panel.y+.5*panel.h};
    }
    if (gate && (escort || blocking_mortar || break_pursuit || cover_target)) gate = nullptr;
    bool early_volley = false;
    if (!gate && !threat && !cover_target && !shot.impact && !quick_elimination && !pinned &&
        !(heavy && reaching_volley == tick)) {
        DuelShot free_shot = approach_volley(tank, origin, waypoint);
        if (free_shot.impact) {
            duel = free_shot;
            engage = true;
            target = duel.aim;
            early_volley = true;
        }
    }
    // A runner can be inside nominal tower range but still have a wall
    // in front of the gun. Keep the existing tower and gate priorities.
    if (!engage && !threat && !gate && !shot.impact && tank.role == "assault") {
        const DuelShot response = blocked_response(tank, origin, waypoint);
        if (response.impact) {
            duel = response;
            target = response.aim;
            engage = true;
            early_volley = true; // reserve the double shot for the tower
        }
    }
    if (tank.role == "assault" && !threat && !gate && !engage && !shot.impact) {
         const DuelShot assist = free_heavy(tank,origin);
         if (assist.impact && assist.damage > 0) {
             duel = assist;
             target = assist.aim;
             engage = early_volley = true;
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
    if (reentering && !tower_available) target = trail_pos;
    SmokePlan smoke;
    if (heavy && !gate && !waiting_gate && !tower_available && duel.total_damage <= 0)
        smoke = defensive_smoke(tank, origin);
    if (smoke.valid) {
        target = smoke.point;
        engage = false;
    }
    const bool waiting_for_lane = tank.role == "scout" && phase_priority &&
        finish_lane_tick == tick && !tower_available;
    if (waiting_for_lane) {
        target = tower.pos;
        engage = false;
    }
    // The second round fires automatically, even while the ordinary
    // reload counter is still high. A tower or gate burst has no mark.
    if (tank.role == "assault" && tank.burst > 0 && tick + tank.burst == burst_contact_due) {
        for (const Tank& foe : enemies) {
            if (foe.id != burst_contact_id || foe.shielded || distance(origin,foe.pos) > 3.5) continue;
            Tank follow = tank;
            follow.reload = tank.burst;
            const DuelShot second = duel_shot(follow,origin,foe);
            if (!second.impact) break;
            const Vec ray = second.aim-origin;
            if (std::abs(angle_difference(std::atan2(ray.y,ray.x),tank.turret)) > tank.burst*PI/5 + 1e-5)
                break;
            target = second.aim;
            break;
        }
    }
    double gap = distance(origin, target);
    bool fire = probe_shot || gate || blocked_by_grass || (engage ? duel.total_damage > 0 : tower_available);
    if (waiting_for_lane || (reentering && !tower_available)) fire = false;
    if (edging && !tower_available) {
        if (stalled_ticks[tank.id]>=3 && distance(tank.pos,edge_aim)<1.12)
            origin=tank.pos;
        target = edge_aim;
        gap = distance(origin,target);
        fire = gap <= 1.7 && clear_shot(origin,target) && !resource_blocks(origin,target);
    }
    const double aim = std::atan2(target.y - origin.y, target.x - origin.x);
    const bool can_release = tank.reload <= 1 &&
        std::abs(angle_difference(aim, tank.turret)) <= PI / 5 + 1e-5;
    if (fire && heavy && !gate && !engage && can_release &&
        (await_full_blast(tank, origin) ||
         improve_first_blast(tank, origin, direction, shot) ||
         wait_for_mortar_finisher(tank, origin, waypoint, direction, shot))) fire = false;
    picojson::object result;
    result["id"] = Json(double(tank.id));
    result["x"] = Json(direction.x);
    result["y"] = Json(direction.y);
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
    if (burst && can_release && engage && !gate && !escort && !early_volley &&
        chosen && !chosen->shielded && distance(origin,chosen->pos) < 2.6) {
        burst_contact_id = chosen->id;
        burst_contact_due = tick + 4;
    }
    if (shield && isolated_round(tank,origin)) shield = false;
    result["skill"] = Json(shield || burst || smoke.valid);
    // Follow-up rounds are automatic and bypass the offer scheduler.
    if (tank.role == "assault" && tank.burst == 1 && tower_available &&
        !engage && !gate && std::abs(angle_difference(aim,tank.turret)) <= PI/5+1e-5)
        assault_started_siege = true;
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
