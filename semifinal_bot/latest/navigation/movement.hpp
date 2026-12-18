#pragma once

#include "../bot.hpp"

namespace zcy {

inline bool Bot::boost_for_move(const Tank& tank, Vec waypoint, const Tank* threat) const {
    if (distance(tank.pos, waypoint) <= 2.0) return false;
    const Tower& tower = towers[1 - side];
    // Boost takes twice as long to recharge as a respawn. If a scout
    // already in contact can finish a reloading assault before it fires
    // again, save the charge for re-entry unless it can break sight.
    if (!threat && tank.role=="assault" && tank.hp<=48 && !tank.burst &&
        tank.reload>2 && tank.boost_cooldown<=1 && tower.locks>=2 &&
        shots.empty() && !incoming_mortar_targets(tank,6)) {
        for (const auto& marker : enemies) {
            if (marker.role!="scout" || !marker.reload_known || marker.reload>=tank.reload ||
                distance(marker.pos,tank.pos)>1.45 || !clear_shot(marker.pos,tank.pos)) continue;
            bool escape=false;
            for (int i=0;i<16 && !escape;++i) {
                const Vec cmd{std::cos(i*PI/8),std::sin(i*PI/8)};
                Vec p=tank.pos;
                double yaw=tank.heading;
                for (int j=0;j<std::max(1,marker.reload);++j) {
                    const Vec q=drive_position(p,drive_step(cmd,yaw,3.625-.05625*j));
                    if (segment_distance(p-marker.pos,q-marker.pos)<.76) break;
                    p=q;
                    if (!clear_shot(marker.pos,p)) { escape=true; break; }
                }
            }
            if (!escape) return false;
        }
    }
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

inline Vec Bot::movement(const Tank& tank, Vec waypoint, bool boost, const Tank* pursuer,
         const Tank* screened) const {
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
        bool turns_back, tower_window, in_range;
    };
    std::vector<DriveOption> options;
    double lowest_damage = INF;
    const int ready_step = tank.burst > 0 ? tank.burst : std::max(1, tank.reload);
    const bool siege = tank.role == "assault" || tank.role == "heavy";
    // A scout reloading on a live tower lane may be the only direct
    // attacker left. The higher of the two direct hits can remove it
    // before the next volley, even with more than 16 HP remaining.
    const bool exposed_scout = !siege && tank.hp+tank.shield_hp<=24 &&
        !shots.empty() && tank.reload>1 &&
        plan_tower_shot(tank.pos,false,true).impact;
    const bool check_direct = siege || exposed_scout;
    // Once the screen is alongside us, increasing separation backwards
    // lets an equally fast scout shepherd the runner away from the tower.
    // A destructible gate can open a shorter path. Keep the gate plan
    // until it is gone instead of trying to squeeze into a closed lane.
    const auto stall_state = stalled_ticks.find(tank.id);
    const bool stalled_scout_contact = tank.role == "assault" && pursuer &&
        pursuer->role == "scout" && stall_state != stalled_ticks.end() &&
        stall_state->second >= 3 && distance(pursuer->pos, tank.pos) < 1.55;
    const bool slipping_past = pursuer && pursuer->role == "scout" &&
        tank.role == "assault" && distance(pursuer->pos, tank.pos) < 3.5 &&
        (covers.empty() || stalled_scout_contact) && tower_distance < 19 &&
        (!plan_tower_shot(tank.pos, false, true).impact || stalled_scout_contact);
    const Vec forward = (towers[1-side].pos - tank.pos).unit();
    const bool pressure_lane = tank.role == "assault" && ready_step <= 7 &&
        tower_distance < 16.4 && !enemies.empty();
    const bool under_barrage = tank.role == "assault" && std::any_of(artillery.begin(), artillery.end(),
        [&](const Artillery& shell) {
            return shell.ticks >= 1 && shell.ticks <= 7 &&
                distance(tank.pos, shell.pos) <= 2.5 + 0.37 * shell.ticks;
        });
    // A scout already closing on the heavy can finish it a reload
    // earlier after a single splash. Look all the way to impact.
    int horizon = 7;
    bool marked_blast = false;
    if (tank.role == "heavy" && tower_distance <= 11.45 &&
        std::any_of(enemies.begin(),enemies.end(),[&](const Tank& enemy){
            return enemy.role == "scout" && distance(enemy.pos,tank.pos) < 5.5;
        })) {
        for (const auto& shell : artillery) {
            if (shell.ticks < 1 || shell.ticks > 10 ||
                distance(tank.pos,shell.pos) > 2.5 + .37*shell.ticks) continue;
            marked_blast = true;
            horizon = std::max(horizon,shell.ticks);
        }
    }
    const bool hold_volley = marked_blast && ready_step<=horizon &&
        plan_tower_shot(tank.pos,true,true,ready_step).impact && towers[1-side].shield <= ready_step+4;
    double protected_damage = INF;
    const double incoming_weight = tank.shield_hp >= 24 ? 0.20 : 1.0;
    auto rush = race_push_until.find(tank.id);
    const bool entering_grass = tank.role == "scout" && last_grass_probe == tick;
    bool pushing = opening_run || mortar_run || entering_grass ||
        (rush != race_push_until.end() && tick < rush->second && tank.hp > 32);
    const int pursuer_ready = pursuer ? std::max(2, pursuer->reload) : 0;
    const double pursuit_weight = pursuer && tank.hp <= (pursuer->role == "heavy" ? 16.0 : 48.0)
        ? 3.5 : 2.0;
    std::vector<Vec> candidates{desired, {0, 0}};
    for (int i = 0; i < 16; ++i) {
        double angle = 2 * PI * i / 16;
        candidates.push_back({std::cos(angle), std::sin(angle)});
    }
    // At a gate or a sharp bend, a crossing vehicle rarely keeps its
    // current velocity for seven ticks. Stop extrapolating after three
    // but retain its predicted footprint for the rest of the rollout.
    const bool station_crossing = tank.role == "heavy" && field_name == u8"珞喻·雨夜车站" &&
        tower_distance < 19.5;
    // On the two-gate approach, the assault and the screening scout
    // cross for longer than at a single bend. Check their continuing
    // movement before committing to the same exit.
    const bool gate_crossing = tank.role == "assault" && field_name == u8"拓竹·双闸货站";
    const bool assault_turn = tank.role == "assault" &&
        (field_name == u8"青年园·月下回廊" || field_name == u8"拓竹·线材料仓");
    // On the red lake approach the scout must turn into the center
    // before the mortar is isolated. Preserve the short projection
    // through the bend, including the grass corridor interception.
    const bool mortar_turn = tank.role == "heavy" && field_name == u8"云端·悬空平台";
    const bool scout_turn = tank.role == "scout" &&
        (field_name == u8"喻园·折线草廊" || (side == 0 && field_name == u8"东九·湖光"));
    const bool tight_turn = station_crossing || assault_turn || mortar_turn || scout_turn;
    const int collision_horizon = enemies.empty() ? horizon :
        gate_crossing ? 5 : tight_turn ? 3 : horizon;
    // In the grass corridor a scout can follow a wounded heavy through
    // the whole approach. Price the next aimed shot before it is fired.
    const bool exposed_heavy = tank.role == "heavy" && field_name == u8"喻园·折线草廊" &&
        tank.hp <= 76 && tower_distance < 19.5 && !enemies.empty();
    // Keep some awareness at full health and reach full weight at 64 HP.
    const double aimed_enemy_weight = tank.role == "assault" || exposed_heavy
        ? clamp((104.0 - tank.hp) / 40.0, 0.30, 1.0) : 0.0;
    for (Vec candidate : candidates) {
        Vec pos = tank.pos;
        double heading = tank.heading;
        double risk = 0;
        std::vector<double> mortar_damage_by_shell(artillery.size(), 0.0);
        std::vector<bool> direct_hits(check_direct ? shots.size() : 0, false);
        double direct_damage = 0;
        bool tower_window = false;
        bool turns_back = false;
        bool following_route = distance(candidate, desired) < 1e-6;
        bool reached_waypoint = false;
        std::vector<double> aimed_enemy_risk(
            aimed_enemy_weight > 0.0 ? enemies.size() : 0, 0.0);
        double combat_strafe = 0;
        double screen_value = 0;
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
                        const Vec other_before = other.pos + other.velocity * std::min(collision_horizon, step - 1);
                        const Vec other_after = other.pos + other.velocity * std::min(collision_horizon, step);
                        double closest = segment_distance(pos - other_before, next - other_after);
                        // The engine cancels both translations on any swept
                        // overlap, even if the proposed endpoints are farther
                        // apart. Match that rule so the rollout does not keep
                        // selecting a sidestep that will be cancelled in play.
                        if (closest < 0.76 - 1e-6) blocked = true;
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
            if ((under_barrage || pressure_lane || marked_blast) && step == ready_step) {
                const TowerShot lane = plan_tower_shot(pos, marked_blast, true, step);
                tower_window = lane.impact && ready_step - 1 + lane.impact >= towers[1 - side].shield;
            }
            for (size_t i = 0; i < shots.size(); ++i) {
                const Shot& shot = shots[i];
                Vec bullet = shot.pos + shot.dir * (step * 1.2);
                Vec bullet_before = bullet - shot.dir * 1.2;
                double gap = segment_distance(previous - bullet_before, pos - bullet);
                // Resolve movement first and count each round only once.
                if (check_direct && !direct_hits[i] &&
                    segment_distance(pos - bullet_before, pos - bullet) <= 0.42 &&
                    clear_shot(shot.pos, pos) && !resource_blocks(shot.pos, pos)) {
                    direct_hits[i] = true;
                    direct_damage += exposed_scout ? 24. : 16.;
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
                const double initial_gap = distance(tank.pos, enemy.pos);
                // Outside the predicted launch window a sidestep only
                // delays the next volley. Keep the original route then.
                const bool close_scout_hunt = tank.role == "assault" && enemy.role == "scout" &&
                    initial_gap <= 5.2 && enemy.reload_known && enemy.reload<=3 &&
                    launch_tick <= std::max(1,enemy.reload)+1 && !tank.burst &&
                    opening_run && !paired_gate.active &&
                    dot(enemy.velocity,tank.pos-enemy.pos)>0. &&
                    dot(enemy.pos-tank.pos,towers[1-side].pos-tank.pos)>0. &&
                    !resource_blocks(origin,pos);
                if (launch_tick >= std::max(0, enemy.reload - 1) && along > 0.3 &&
                    along < 12.8 && across < 0.9 && clear_shot(origin, pos)) {
                    // A full speed approach used to discount every forecast
                    // shot to 28 percent. Keep that preference for open lanes,
                    // while pricing an imminent close scout attack as a real
                    // hit so the runner can sidestep before contact.
                    const double push_discount = pushing && !close_scout_hunt ? 0.28 : 1.0;
                    const double hunter_weight = close_scout_hunt
                        ? (initial_gap <= 2.8 ? 1.8 : 1.35) : 1.0;
                    risk += incoming_weight * push_discount * hunter_weight * (0.9 - across) *
                            (enemy.role == "assault" ? 2.0 : 1.5);
                }

                if (initial_gap < 8.0 && initial_gap > 1.4) {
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
            if (pursuer && !slipping_past && step == pursuer_ready && aimed_enemy_risk.empty())
                risk += pursuit_weight * pursuit_exposure(*pursuer, pos, step);
            for (size_t index = 0; index < aimed_enemy_risk.size(); ++index) {
                const Tank& enemy = enemies[index];
                if (enemy.role == "heavy" || enemy.hp <= 0) continue;
                aimed_enemy_risk[index] = std::max(aimed_enemy_risk[index],
                    aimed_enemy_weight * tank_incoming_risk(enemy, pos, step));
            }
            for (size_t index = 0; index < artillery.size(); ++index) {
                const Artillery& shell = artillery[index];
                const int tolerance = (under_barrage || marked_blast) ? 0 : 1;
                if (std::abs(shell.ticks - step) > tolerance) continue;
                double gap = distance(pos, shell.pos);
                double blast_damage = mortar_damage_at(gap);
                if (blast_damage <= 0) continue;
                // The assault spends its shield once across simultaneous impacts.
                if (!check_direct) blast_damage = std::max(0.0, blast_damage - tank.shield_hp);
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
        for (double shot_risk : aimed_enemy_risk) risk += shot_risk;
        double mortar_damage = 0;
        for (double damage : mortar_damage_by_shell) mortar_damage += damage;
        const double impact_damage = check_direct ?
            std::max(0.0, mortar_damage + direct_damage - tank.shield_hp) : mortar_damage;
        risk += 0.18 * impact_damage;
        double progress = distance(tank.pos, waypoint) - distance(pos, waypoint);
        double score = (pushing ? 5.0 : 2.5) * progress - risk;
        if (slipping_past) {
            Vec marker = pursuer->pos + pursuer->velocity * 4;
            if (!free_point(marker)) marker = pursuer->pos;
            const Vec relative = pos - marker;
            const double ahead = dot(relative, forward);
            const double side_gap = std::abs(relative.x * forward.y - relative.y * forward.x);
            const double closing = tower_distance - distance(pos, towers[1-side].pos);
            // Give a side step around a blocking vehicle value before
            // the next corner becomes visible. Keep damage checks below.
            const bool passed = ahead > 0.75 && closing > 0.2;
            score += 3.0 * closing + (passed ? 3.5 : 1.7 * std::min(side_gap, 1.35));
            if (plan_tower_shot(pos, false, true).impact) score += 5.0;
            if (!clear_shot(marker, pos)) score += 1.5;
            if (stalled_scout_contact)
                score += 2.0 * clamp(distance(pos, marker) - distance(tank.pos, pursuer->pos), 0.0, 1.5);
        }
        score += screened ? screen_value : 1.8 * combat_strafe;
        if (entering_grass && distance(pos, waypoint) < 0.17) score += 4.0;
        if (mortar_run && plan_tower_shot(pos, true, false).impact) score += 4.0;
        if (opening_run) {
            const Vec tower = towers[1 - side].pos;
            score += 2.0 * (distance(tank.pos, tower) - distance(pos, tower));
            if (plan_tower_shot(pos, false, true).impact) score += 3.0;
        }
        int stalled = stalled_ticks.count(tank.id) ? stalled_ticks.at(tank.id) : 0;
        if (remaining > 0.65 && stalled >= 4)
            score += std::min(4.0, 0.75 * (stalled - 3)) * distance(pos, tank.pos);
        if (tower_window) score += 3.0;
        if (marked_blast && distance(pos,towers[1-side].pos)<=11.45 && (!hold_volley || tower_window))
            protected_damage = std::min(protected_damage,impact_damage);
        lowest_damage = std::min(lowest_damage, impact_damage);
        options.push_back({candidate, impact_damage, score, turns_back, tower_window,
                           !marked_blast || distance(pos,towers[1-side].pos)<=11.45});
    }
    // Compare every path to the same minimum. A sequence of slightly worse
    // candidates must not drift back into the blast as route scores rise.
    const bool protect_sieger = under_barrage || (siege && !shots.empty());
    const double slack = lowest_damage >= tank.hp ? 1.0 : (protect_sieger ? 3.0 : INF);
    bool best_turns_back = true;
    for (const DriveOption& option : options) {
        if (lowest_damage < tank.hp && option.damage >= tank.hp) continue;
        if (option.damage > lowest_damage + slack) continue;
        if (marked_blast && protected_damage<tank.hp &&
            (!option.in_range || option.damage > protected_damage+3.) &&
            (shots.empty() || protected_damage<=lowest_damage+slack)) continue;
        if (hold_volley && !option.tower_window && protected_damage<tank.hp &&
            protected_damage<=lowest_damage+3.) continue;
        if (option.turns_back && !best_turns_back) continue;
        if ((best_turns_back && !option.turns_back) || option.score > best_score) {
            best_turns_back = option.turns_back;
            best_score = option.score;
            best = option.direction;
        }
    }
    return distance(best, desired) < 1e-6 ? best * approach : best;
}

inline Vec Bot::drive_step(Vec command, double& heading, double speed) {
    if (command.length() < 1e-8) return {};
    double direction = std::atan2(command.y, command.x);
    double turn = angle_difference(direction, heading);
    if (std::abs(turn) > PI / 2) turn = angle_difference(direction + PI, heading);
    heading += clamp(turn, -PI / 10, PI / 10);
    if (std::abs(turn) > PI / 4) return {};
    double forward = std::min(1.0, command.length()) * std::cos(direction - heading);
    return Vec{std::cos(heading), std::sin(heading)} * (0.1 * speed * forward);
}

}  // namespace zcy
