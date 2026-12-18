#pragma once

#include "../bot.hpp"

namespace zcy {

inline Json Bot::action(const Tank& tank, const Tank* threat, Vec waypoint, const Tank* cover_target,
        bool phase_priority) {
    // Cut in on the tower side of a visible runner before committing
    // the spare scout to the siege. Keep existing defense and escort orders.
    if (tank.role == "scout" && !threat && !cover_target && tank.hp > 16 &&
        tick >= 30 && towers[1-side].hp > 32) {
        const bool bridge = field_name == u8"云端·悬空平台";
        const bool lake = field_name == u8"东九·湖光";
        const bool grass = field_name == u8"喻园·折线草廊";
        if (bridge || lake || grass) {
            // The bridge funnels runners late. On the lake a scout must
            // leave the bank sooner to cut off the opposite approach.
            const Vec home = towers[side].pos;
            for (const Tank& runner : enemies) {
                if (runner.role != "assault" || runner.hp <= 0) continue;
                const double gap = distance(tank.pos, runner.pos);
                if (gap > (lake ? 10. : 7.) ||
                    distance(runner.pos, home) > (bridge ? 14. : 19.5)) continue;
                const Vec lead = runner.pos + runner.velocity * std::min(5., gap * 1.7);
                Vec block = lead + (home - lead).unit() * 1.05;
                if (!clear_path(tank.pos, block)) block = runner.pos;
                if (!clear_path(tank.pos, block) || incoming_mortar_targets(tank, 5)) continue;
                threat = &runner;
                waypoint = block;
                break;
            }
        }
    }
    mark_sieger(tank, threat, cover_target, waypoint, phase_priority);
    cover_marked_ally(tank, threat, cover_target, waypoint, phase_priority);
    const bool cutting = scout_cutoff(tank, threat, cover_target, waypoint, phase_priority);
    const Tank* pursuer = threat ? nullptr : siege_pursuer(tank);
    const Tank* guard = threat ? nullptr : approaching_guard(tank);
    const Tank* pressure = guard ? guard : pursuer;
    const bool early_return = !threat && !cover_target && rejoin_siege_pair(tank,waypoint);
    const bool returning = early_return || (!threat && !cover_target && (!pressure ||
        (tank.role == "assault" && tank.hp > 48 && pressure->role == "scout" &&
         distance(tank.pos,pressure->pos) > 1.7 && towers[1-side].hp <= 110)) &&
        finish_approach(tank,waypoint));
    const bool recovering = !returning && !threat && !cover_target && !close_escape_active[tank.id] &&
        recover_volley(tank, waypoint);
    const bool heavy_pair = tank.role == "heavy" && !threat && !cover_target &&
        !recovering && !close_escape_active[tank.id] && stage_heavy_pair(tank);
    if (heavy_pair) waypoint = tank.pos;
    const bool staging = heavy_pair || (!recovering && !threat && !cover_target &&
        (tank.role != "scout" || phase_priority) && cycle_station(tank, waypoint));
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
    const bool outer_approach = !threat && !cover_target && !staging && !returning &&
        !recovering && !tank.burst && opening_flank(tank,waypoint);
    bool boost = boost_for_move(tank, waypoint, threat);
    // Reserve the sprint for the third segment. A full-speed reload
    // run lets the second round of a late burst reach the tower early.
    if (tank.role=="assault" && side==0 && field_name==u8"光谷·屋顶花园" &&
        tank.pos.x>=20. && tank.pos.y>14. && !threat && !cover_target &&
        towers[1].locks>0 && towers[1].locks<3 &&
        !incoming_mortar_targets(tank,7) && tank.hp>48 &&
        std::none_of(enemies.begin(),enemies.end(),[&](const Tank& e){
            return distance(e.pos,tank.pos)<6.;
        })) {
        if (towers[1].locks==2 || towers[1].shield>=8) boost=false;
        else if (tank.reload>=8 && tank.boost_cooldown<=1) boost=true;
    }
    if (paired_gate.active && tank.role=="scout" && tick<12 && !threat)
        boost=true;
    if (staging) boost = false;
    const Tank* close_fire = pursuer && pursuer->role != "heavy" && tank.role == "assault" &&
        !plan_tower_shot(tank.pos, false, true).impact ? pursuer : nullptr;
    const bool leaving_spawn = tank.role == "scout" && tick < 12 && !threat && !cover_target &&
        enemies.empty() && distance(tank.pos, towers[side].pos) < 3.6;
    const Tank* moving_threat = tank.role != "scout" && pressure && pressure->role != "heavy"
        ? pressure : nullptr;
    if (tank.role=="assault" && threat && threat->role=="scout" &&
        distance(tank.pos, threat->pos) < 2.15 &&
        (tank.hp<=48 || stalled_ticks[tank.id] >= 3))
        moving_threat = threat;
    const Tank* close_duel_scout = nullptr;
    // Keep the post-route contact dodge available before a close scout drains the assault tank.
    if (tank.role == "assault" && !tank.burst) {
        double closest = 2.15;
        for (const Tank& enemy : enemies) {
            const double gap = distance(tank.pos, enemy.pos);
            if (enemy.role != "scout" || enemy.hp <= 0 || gap >= closest ||
                !clear_shot(tank.pos, enemy.pos) || !threatens_sieger(enemy, tank)) continue;
            closest = gap;
            close_duel_scout = &enemy;
        }
    }
    Vec direction = (leaving_spawn || pin) ? (waypoint - tank.pos).unit() :
        movement(tank, waypoint, boost, moving_threat, screened);
    if ((returning || (tank.role == "scout" && (trail_step == tick || tick < idle_scout_until))) &&
        shots.empty() && (artillery.empty() || early_return)) {
        const Vec delta = waypoint - tank.pos;
        direction = delta.unit() * std::min(1., 10*delta.length()/next_move_speed(tank,boost));
    }
    if (recovering && shots.empty() && artillery.empty() && !pressure &&
        distance(waypoint, tank.pos) > .55)
        direction = (waypoint - tank.pos).unit();
    if (!threat && tank.role != "scout" && shots.empty() && artillery.empty())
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
        if (!staging && !recovering && !returning && tick >= bypass_deadline)
            direction = cross_screen(tank, direction, boost);
    }
    if (tank.role != "scout" && !threat && !waiting_gate && !lane_packs.empty() &&
        shots.empty() && artillery.empty())
        direction = lane_step(tank,direction,boost);
    if (tank.role == "heavy" && !threat && !waiting_gate && !staging && !recovering) {
        direction = break_screen(tank,direction,boost);
        direction = cross_grass(tank,direction,boost);
        direction = unpin_heavy(tank,direction,boost);
        direction = share_corridor(tank,direction,boost);
        direction = skirt_grass(tank,direction,boost);
        // A short dodge must not spend a 35-tick reload on the
        // passing scout if we are still on course for the first hit.
        if (tick <= corridor_until && tick-corridor_tick <= 4 &&
            tank.hp > 48 && distance(tank.pos,towers[1-side].pos)>11.5 &&
            clear_path(tank.pos,corridor_exit))
            reaching_volley = tick;
    }
    // Recorded siege waypoints do not account for traffic on the bridge.
    if (tank.role == "heavy" && !threat && !staging && !waiting_gate)
        direction = pass_runner(tank,direction,boost);
    if (tank.role == "heavy" && !threat && !staging && !waiting_gate)
        direction = pass_opening_screen(tank,direction,boost);
    if (tank.role == "scout" && !threat && !cover_target) {
        final_pair(tank,direction,boost);
        if (clear_partner(tank,direction)) boost = false;
    }
    if (tank.role == "assault" && !threat && !staging && !recovering && !returning &&
        !waiting_gate && !tank.burst)
    {
        direction = pass_gap(tank,direction,boost);
        direction = take_strip(tank,direction,boost);
        if (!cover_target && tick >= bypass_deadline)
            direction = run_rail(tank,direction,boost);
    }
    if (tank.role == "assault" && !threat && !cover_target && !returning &&
        !staging && !recovering && tick >= bypass_deadline) {
        direction = pass_column(tank,direction,boost);
        direction = enter_grass_edge(tank,direction,boost);
        direction = skip_lane_reversal(tank,direction,boost);
    }
    const bool uncovering = tank.role == "assault" && !threat && !cover_target &&
        !waiting_gate && uncover_burst(tank,direction,boost);
    if (tank.role == "assault" && !threat && !cover_target && stage_last_burst(tank,direction))
        boost = false;
    else if (tank.role == "assault" && !threat && !cover_target)
        direction = close_final_lane(tank,direction,boost);
    if (tank.role == "scout" && (partition_tick == tick || strip_tick == tick)) {
        const Vec delta = waypoint - tank.pos;
        direction = delta.unit() * std::min(1.,10.*delta.length()/next_move_speed(tank,boost));
    }
    const bool siege_pair = tank.role == "scout" && siege_pair_tick == tick;
    if (tank.role == "scout" && outer_lane_tick == tick) direction = {};
    if (tank.role != "heavy" && !staging && !waiting_gate && !tank.burst)
        direction = clear_station(tank,direction,boost);
    if (tank.role=="assault" && !threat && !cover_target && !tank.burst)
        direction = pass_hidden_guard(tank,direction,boost);
    if (tank.role=="assault" && !threat && !cover_target && !waiting_gate && !tank.burst)
        direction=pass_last_screen(tank,direction,boost);
    if (tank.role=="assault")
        direction = cover_last_volley(tank,direction,boost);
    if (tank.role=="scout" && !threat && rim_tick==tick) {
        const Vec delta=rim_position-tank.pos;
        direction=delta.length()<.015 ? Vec{} :
            delta.unit()*std::min(1.,10.*delta.length()/next_move_speed(tank,boost));
    }
    if (siege_pair && (towers[1-side].shield || towers[1-side].hp <= 43) &&
        plan_tower_shot(tank.pos,false,true).impact)
        direction = {};
    if (tank.role=="scout" && !threat && !cover_target && !siege_pair &&
        !reentering && !edging && rim_tick!=tick)
        direction=prepare_scout_pulse(tank,direction,boost);
    if (tank.role=="assault" && !threat && !cover_target && !waiting_gate && !tank.burst)
        direction=leave_hidden_contact(tank,direction,boost);
    if (tank.role == "assault" && !threat && !cover_target && !waiting_gate && !tank.burst &&
        !close_duel_scout)
        direction = escape_visible_contact(tank, direction, boost);
    if (outer_approach && contact_escape_tick!=tick)
        direction = steer_flank(tank,waypoint,direction,boost);
    if (paired_gate.active && contact_escape_tick!=tick && !threat && (!cover_target || tank.role=="scout"))
        direction = steer_gate_entry(tank,direction,boost);
    if (tank.role=="assault" && !threat && !cover_target)
        direction = take_gate_slot(tank,direction,boost);
    if (tank.role=="assault" && !threat && !cover_target)
        direction = lower_station_pass(tank,direction,boost);
    if (tank.role=="assault" && !threat && !cover_target) {
        direction = lake_join(tank,direction,boost);
        direction = station_counterflow(tank,direction,boost);
        direction = roof_relay(tank,direction,boost);
        direction = gate_upper(tank,direction,boost);
        direction = spool_pass(tank,direction,boost);
    }
    if (tank.role=="scout" && scout_outer_tick==tick && !threat && !cover_target)
        direction = steer_flank(tank,scout_outer_goal,direction,boost);
    if (tank.role=="scout" && roof_tick==tick && !threat)
        direction = steer_flank(tank,roof_bend,direction,boost);
    if (tank.role=="scout" && grove_step==tick && !threat)
        direction = steer_flank(tank,grove_turn,direction,boost);
    if (tank.role=="scout" && bridge_step==tick && !threat)
        direction = steer_flank(tank,bridge_turn,direction,boost);
    if (tank.role=="scout" && screen_grass_step==tick && !threat) {
        const Vec delta=screen_grass_point-tank.pos;
        direction=delta.unit()*std::min(1.,10.*delta.length()/next_move_speed(tank,boost));
    }
    if (tank.role=="scout" && gate_cross_tick==tick && !threat)
        direction = steer_flank(tank,gate_cross_goal,direction,boost);
    if (tank.role=="scout" && support_step==tick && !threat)
        direction = safe_mortar_steer(tank,support_bend,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate && !staging &&
        !recovering && !paired_gate.active)
        direction = approach_past_mortar(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate && !staging && !recovering)
        direction = clear_mortar_pass(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=lake_barrage(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate && !staging)
        direction=roof_inside_pass(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=roof_unpin(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=wire_flight(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=moon_cover(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=shelter_mortar(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=moon_return(tank,direction,boost);
    if (tank.role=="heavy" && !threat && !waiting_gate)
        direction=print_exit(tank,direction,boost);
    if (tank.role=="assault" && contact_escape_tick!=tick && !threat && !cover_target)
        direction = rush_last_burst(tank,direction,boost);
    if (tank.role=="scout" && bend_contact!=tick && !(pin && finish_mortar_seen==tick))
        direction = sidestep_blocker(tank,direction,waypoint,boost);
    if (!threat && contact_escape_tick!=tick)
        direction = line_up_grass_burst(tank,direction,boost);
    if (!threat && !pin && !staging && !waiting_gate)
        direction = clear_tangent(tank,direction,boost);
    if (!cutting && !threat && !cover_target && !waiting_gate && !staging && !recovering &&
        !tank.burst && !returning && contact_escape_tick != tick)
        direction = relief_lane(tank, direction, boost);
    if (close_duel_scout)
        direction = escape_visible_contact(tank, direction, boost, close_duel_scout);
    if (tank.role == "assault" && !threat && !cover_target)
        direction = attack_crossing(tank, direction, boost);
    if (tank.role == "assault" && !threat && !cover_target && !tank.burst)
        direction = run_shoulder(tank, direction, boost);
    if (tank.role == "assault" && !threat && !cover_target)
        direction = keep_lane(tank, direction, boost);
    if (tank.role == "assault" && !waiting_gate && !cover_target)
        direction = pass_pursuer(tank, direction, boost);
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
    if (tank.role == "heavy") {
        // Only count a failed translation if the previous command passed
        // both terrain and visible vehicle checks. Turning alone is normal.
        const auto& prev = heavy_intent;
        if (prev.tick == tick-1 && distance(prev.start, tank.pos) < .02 &&
            distance(prev.start, prev.end) >= .12)
            ++heavy_blocked_steps;
        else
            heavy_blocked_steps = 0;
        heavy_intent = {tank.pos, origin, tick};
    }
    const Tower& tower = towers[1 - side];
    const bool heavy = tank.role == "heavy";
    const TowerShot shot = plan_tower_shot(origin, heavy, true, 1, &tank);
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
    const bool burst_finish = close_fire && !escort && tank.skill_ready && duel.damage > 0 && nearest <= 2.2 &&
        close_fire->hp <= 2 * duel.damage && close_fire->reload > duel.impact + 3;
    const bool break_pursuit = pursuer && !pursuer->shielded && duel.impact > 0 &&
        (!shot.impact || tower.shield > shot.impact) &&
        (heavy || pinned || quick_elimination || burst_finish || enemy_blocks_path(tank, waypoint) ||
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
    if ((phase_priority || tank.burst || advancing) && tower_available && !threat) engage = false;
    if (engage) {
        target = duel.aim;
    } else if (cover_target && !tower_available) {
        target = duel.impact ? duel.aim : cover_target->pos;
    } else if (!shot.impact && chosen && !reserve_for_tower) {
        target = chosen->pos;
    }
    if (tank.role == "assault" && !threat && !quick_elimination && !break_pursuit) {
        // v308：无塔的射界、且塔当前打不到时，允许突击顺手打可见敌人，
        // 不再整段时间干站着等塔射界（对#1 16 局实测：我方突击每 10s 开 1.52 炮，
        // 敌方突击 3.39 炮；存活时长相同 394s vs 410s）。
        // An optional duel delays the next tower volley by a reload.
        // Retain the shot only if the approach is open and we can survive.
        const bool save_round = reserve_for_tower && tank.hp > 32 && !pinned &&
            !enemy_blocks_path(tank, waypoint) && nearest > 0.0 &&
            (field_name == u8"青年园·月下回廊" || field_name == u8"拓竹·双闸货站" ||
             (side == 1 && field_name == u8"东九·湖光"));
        const bool free_shot = !save_round && !tower_available && duel.total_damage > 0 && chosen &&
            !chosen->shielded && tank.reload <= 1 && nearest < 5.5;
        if (free_shot) {
            engage = true;
            target = duel.aim;
        } else {
            engage = false;
            target = shot.impact ? shot.aim : tower.pos;
        }
    }
    if (tank.role == "assault" && !threat && !escort && !quick_elimination && !burst_finish &&
        hold_opening(tank,chosen,origin,shot,duel)) {
        engage = false;
        target = shot.aim;
    }
    Vec opening;
    const Cover* gate = !threat && !shot.impact ? opening_shot(tank, origin, opening) : nullptr;
    if (waiting_gate) {
        gate = &covers.front();
        const Rect& panel = gate->rect;
        opening = {panel.x+.5*panel.w,panel.y+.5*panel.h};
    }
    if (paired_gate.active && !threat && !shot.impact && tank.role != "scout")
        gate = assigned_panel(tank,origin,opening);
    if (gate && (escort || blocking_mortar || break_pursuit || cover_target)) gate = nullptr;
    if (gate && !threat && tank.role=="assault" &&
        bypass_side_cover(tank,origin,opening,direction,boost))
        gate=nullptr;
    bool early_volley = false;
    bool wait_for_crossing = false;
    if (!gate && !threat && !cover_target && !shot.impact && !quick_elimination && !pinned &&
        !(heavy && reaching_volley == tick)) {
        DuelShot free_shot = approach_volley(tank, origin, waypoint);
        if (heavy && !engage && !free_shot.impact)
            free_shot = crossing_barrage(tank, origin, heading);
        if (heavy && tank.reload<=1 && !engage)
            wait_for_crossing=refine_crossing_shot(tank,origin,free_shot);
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
    const bool waiting_for_lane = tank.role == "scout" && phase_priority &&
        (finish_lane_tick == tick || outer_lane_tick == tick || rim_tick == tick) && !tower_available;
    if (siege_pair && (shot.impact || tower.shield)) {
        engage = false;
        gate = nullptr;
        target = shot.impact ? shot.aim : tower.pos;
    }
    if (waiting_for_lane) {
        target = tower.pos;
        engage = false;
    }
    if (tank.role == "scout" && !threat && !shot.impact && !gate && !probing &&
        !waiting_for_lane && !siege_pair && !quick_elimination && !reentering && !edging) {
        const auto assist = help_pinned_ally(tank,origin);
        if (assist.impact) {
            duel = assist;
            target = duel.aim;
            engage = true;
        }
    }
    // Prefer an open tower lane if we can still turn to it by release.
    const bool can_switch_to_tower = tank.burst > 0 && tower_available &&
        std::abs(angle_difference(std::atan2(shot.aim.y - origin.y, shot.aim.x - origin.x),
                                  tank.turret)) <= tank.burst * PI / 5 + 1e-5;
    if (!can_switch_to_tower && follow_burst_target(tank, origin, duel)) {
        target = duel.aim;
        engage = true;
        gate = nullptr;
    }
    if (tank.role == "assault" && !tank.burst && !threat && !cover_target &&
        !gate && !shot.impact && !blocked_by_grass && tank.reload <= 4)
        keep_corner_aim(origin, duel, engage, target);
    if (tank.role == "assault" && !engage && !tank.burst && !threat &&
        !gate && !blocked_by_grass)
        prepare_reload_aim(tank, origin, direction, boost, duel, target);
    double gap = distance(origin, target);
    bool fire = probe_shot || gate || blocked_by_grass || (engage ? duel.total_damage > 0 : tower_available);
    // At an exposed corner, take one step of clearance before starting
    // the double. Otherwise the evasion on the next tick can put the
    // automatic follow-up back behind the obstacle.
    if (uncovering && !engage && !tank.burst && !shots.empty() &&
        !plan_tower_shot(tank.pos,false,false).impact) fire = false;
    if (waiting_for_lane || wait_for_crossing || (reentering && !tower_available)) fire = false;
    if (edging && !tower_available) {
        if (stalled_ticks[tank.id]>=3 && distance(tank.pos,edge_aim)<1.12)
            origin=tank.pos;
        target = edge_aim;
        gap = distance(origin,target);
        fire = gap <= 1.7 && clear_shot(origin,target) && !resource_blocks(origin,target);
    }
    if (tank.role == "scout" && !tower_available && !gate && !threat && !siege_pair &&
        !quick_elimination && (hit_grass_edge(tank,origin,target) ||
            (!shot.impact && !phase_priority && track_grass_crossing(tank,origin,target)))) {
        engage = fire = true;
        gap = distance(origin,target);
    }
    if (tank.role=="scout" && !shot.impact && !gate && !siege_pair &&
        !waiting_for_lane && !probing && !reentering && !edging &&
        finish_passing_scout(tank,origin,duel)) {
        target=duel.aim;
        engage=true;
        fire=duel.damage>0.;
        gap=distance(origin,target);
    }
    if (fire && engage && tank.role=="scout" && !gate && !probing &&
        !edging && !reentering && !siege_pair && distance(target,duel.aim)<.01) {
        if (!shot.impact && wait_for_runner_turn(tank,origin,duel)) fire=false;
        else if (tank.reload<=1) target=cover_runner_stop(tank,origin,duel);
    }
    if (fire && engage && !gate && !threat && !tower_available &&
        tank.role=="assault" && distance(duel.aim,target)<.01 &&
        wait_for_scout_clearance(tank,origin,duel)) fire=false;
    if (fire && engage && !gate && !threat && !shot.impact && tank.role=="assault" &&
        save_corner_burst(tank,origin,duel)) fire=false;
    bool counter_burst = false;
    if (tank.role == "assault" && !threat && !gate && !tank.burst &&
        !tower_available && tank.reload <= 4 && towers[1-side].hp > 32) {
        // If a shot at the tower is impossible, turn during reload to
        // meet the approaching scout before it can pin us in the bend.
        const bool bridge = field_name == u8"云端·悬空平台";
        const bool moon = field_name == u8"青年园·月下回廊";
        const bool gate_lane = field_name == u8"拓竹·双闸货站";
        const bool station = field_name == u8"珞喻·雨夜车站";
        const bool rim = field_name == u8"拓竹·线材料仓" || field_name == u8"光谷·屋顶花园";
        const bool grass = field_name == u8"喻园·折线草廊" && !side;
        const bool far = bridge || grass || (side && (moon || rim)) || (!side && gate_lane);
        const bool counter_lane = far || station || moon || gate_lane || rim;
        if (counter_lane) for (const Tank& hunter : enemies) {
            if (hunter.role != "scout" || hunter.hp <= 0 || hunter.shielded ||
                distance(origin, hunter.pos) > (far ? 6. : 3.)) continue;
            const DuelShot counter = duel_shot(tank, origin, hunter);
            if (!counter.impact || counter.damage <= 0) continue;
            target = counter.aim;
            duel = counter;
            engage = fire = true;
            counter_burst = !side && (bridge || station);
            break;
        }
    }
    const double aim = std::atan2(target.y - origin.y, target.x - origin.x);
    const bool can_release = tank.reload <= 1 &&
        std::abs(angle_difference(aim, tank.turret)) <= PI / 5 + 1e-5;
    if (fire && !engage && !gate && can_release && tower_available &&
        tank.role=="assault" && wait_for_double(tank,origin,shot)) fire=false;
    if (fire && heavy && !gate && !engage && can_release &&
        (partner_can_lock(tank,shot) ||
         sync_with_scout(tank,origin,shot) ||
         (!open_bridge_cycle(tank,origin) &&
            (await_full_blast(tank, origin) ||
             improve_first_blast(tank, origin, direction, shot))) ||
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
        if (screen_grass_step==tick && !tank.shielded) shield=true;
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
    // A free shot may have selected a different target than "chosen".
    // Only the actual target's health can justify spending the double shot.
    bool duel_burst = engage && ((!early_volley && (!reserve_burst || pinned || threat ||
        escort || (burst_finish && duel.target_id == close_fire->id) ||
        (chosen && chosen->id == duel.target_id && chosen->hp > 24 && chosen->hp <= 48))) ||
        (!tower_available && !gate && tank.skill_ready &&
        can_release && (finish_crossing_runner(tank,origin,duel) ||
                        burst_before_pass(tank,origin,duel))));
    const bool contact_burst = engage && !threat && !gate && can_release &&
        burst_at_interceptor(tank,origin,direction,boost,duel);
    if (contact_burst) duel_burst = true;
    if (!contact_burst && engage && tank.skill_ready && !threat && !gate && can_release && save_last_burst(tank,duel)) {
        duel_burst = false;
        // A single opportunistic shot can still cost the next lock
        // if the runner is a step away from a clear tower lane.
        if (tower.locks && !shot.impact && !pinned && !quick_elimination &&
            distance(origin,tower.pos) < 16. && distance(duel.aim,origin) > 3. &&
            dot(tower.pos-origin,direction) > 0 && tower.shield < 10) {
            Vec lane;
            if (first_firing_bend(tank,lane,false,true) &&
                distance(tank.pos,lane) <= 3.5 && plan_tower_shot(lane,false,true).impact) {
                const Vec sight = tower.pos-origin;
                result["aim"] = Json(std::atan2(sight.y,sight.x));
                result["fire"] = Json(false);
            }
        }
    }
    if (counter_burst) duel_burst = true;
    bool burst = tank.role == "assault" && tank.skill_ready && fire && tank.reload <= 1 &&
        (gate ? gate->hp > 24 : engage ? duel_burst : hp_until_lock > 16.0);
    if (burst && !gate && !engage && can_release && hold_for_unlock(tank,shot.impact))
        burst = false;
    if (burst && can_release) {
        burst_target = {tick + 4, engage ? duel.target_id : -1, -100, {}};
        for (const Tank& enemy : enemies)
            if (enemy.id == burst_target.enemy) {
                burst_target.observed = enemy;
                burst_target.seen = tick;
                break;
            }
    }
    if (shield && isolated_round(tank,origin)) shield = false;
    result["skill"] = Json(shield || burst);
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

}  // namespace zcy
