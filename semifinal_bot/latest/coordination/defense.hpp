#pragma once

inline Defense Bot::plan_defense() {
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
            int shots_needed = int(std::ceil(enemy.hp / shot_damage));
            double flight = heavy ? 1.0 : std::min(gap, 12.5) / 12.0;
            Vec bearing = enemy.pos - ally.pos;
            double turn = std::abs(angle_difference(std::atan2(bearing.y, bearing.x), ally.turret));
            double kill_time = std::max({approach, ally.reload / 10.0, turn / (2 * PI)}) + flight +
                (shots_needed - 1) * (heavy ? 3.5 : 1.5);
            if (kill_time >= std::min(8.0, home_time)) continue;
            // The assault is the main source of sustained direct tower damage.
            // A nearby enemy alone is not enough reason to pull it off its lane:
            // only interrupt for a fast finishing shot or an enemy already at
            // point-blank range of the home tower. Routine defense stays with
            // the scout or heavy.
            if (ally.role == "assault") {
                const bool fast_finish = enemy.role != "scout" && enemy.hp <= shot_damage &&
                    kill_time <= 2.4 && gap <= 8.0;
                const bool tower_emergency = tower_gap <= 3.2 && kill_time <= 2.8 && gap <= 5.0;
                if (!fast_finish && !tower_emergency) continue;
            }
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
