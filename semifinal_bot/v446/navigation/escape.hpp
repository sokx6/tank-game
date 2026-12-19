#pragma once

inline const Tank* Bot::approaching_guard(const Tank& tank) const {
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
