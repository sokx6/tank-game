#pragma once

// The engine cancels both moves if the swept centres ever approach within
// 0.76. A vehicle can point down an open lane yet never move when the scout
// keeps driving into its side. Evaluate both a stationary and a closing mark.
inline Vec Bot::escape_contact(const Tank& tank, Vec preferred, bool boost) {
    const bool heavy = tank.role == "heavy";
    const Tank* mark = nullptr;
    double mark_gap = INF;
    for (const Tank& e : enemies) {
        const double gap = distance(tank.pos, e.pos);
        const double contact_range = tank.role == "assault" ? 3.25 : 2.15;
        const bool close_assault_collision = tank.role == "assault" && gap < contact_range;
        if (e.role == "scout" && e.hp > 0 && gap < contact_range && gap < mark_gap &&
            (clear_shot(tank.pos, e.pos) || close_assault_collision)) {
            mark = &e;
            mark_gap = gap;
        }
    }
    if (!mark) return preferred;
    const Tower& tower = towers[1-side];
    const double start = distance(tank.pos, tower.pos);
    const Vec away = (tank.pos - mark->pos).unit();
    const double gap = distance(tank.pos, mark->pos);
    const double closing = dot(mark->velocity - tank.velocity, away);
    const bool urgent_assault_dodge = tank.role == "assault" && gap <= 3.25 &&
        (closing > 0.01 || (mark->reload_known && mark->reload <= 2) || gap <= 2.6);
    auto& memory = slip_memory[tank.id];
    const bool committed = memory.first >= tick && tick > 0;
    const bool open = plan_tower_shot(tank.pos, heavy, true).impact;
    if (open && !heavy && tank.reload <= 1 && !tower.shield && !urgent_assault_dodge)
        return preferred;
    if (!committed && stalled_ticks[tank.id] < 2 && gap > 1.2 &&
        (open || dot(mark->velocity, away) < .08) && !urgent_assault_dodge) return preferred;
    // No progress near a pursuer may be an intentional hold at a full
    // damage station. Do not leave a clear shot during the next unlock.
    if (open && tower.shield > 0 && tower.shield <= 11 && tank.reload <= 2 && !urgent_assault_dodge)
        return preferred;
    const double speed = next_move_speed(tank, boost);
    Vec mark_future = mark->pos;
    for (int step = 0; step < 8; ++step) {
        const Vec next = mark_future + mark->velocity;
        if (!free_point(next)) break;
        mark_future = next;
    }
    double best = -INF;
    Vec selected;
    for (int i = -2; i < 32; ++i) {
        Vec dir = i == -2 ? preferred : i == -1 ? away :
            Vec{std::cos(PI*i/16), std::sin(PI*i/16)};
        if (dir.length() < .1) continue;
        Vec p = tank.pos;
        double h = tank.heading;
        double clearance = 0;
        double projectile_risk = 0;
        double direct_damage = 0;
        std::vector<double> mortar_damage(artillery.size(), 0.0);
        std::vector<bool> direct_hits(shots.size(), false);
        const double incoming_weight = tank.shield_hp >= 24 ? .20 : 1.0;
        bool moved = false;
        for (int step = 1; step <= 8; ++step) {
            const Vec previous = p;
            const Vec q = drive_position(p, drive_step(dir, h, std::max(2.5, speed - .05625*(step-1))));
            bool blocked = false;
            for (const auto* group : {&allies, &enemies}) {
                for (const Tank& other : *group) {
                    if (other.id == tank.id) continue;
                    const Vec other_from = other.pos + other.velocity * (step - 1);
                    const Vec other_to = other.pos + other.velocity * step;
                    if (segment_distance(p-other_from, q-other_to) < .7599) blocked = true;
                }
            }
            if (blocked) break;
            for (size_t index = 0; index < shots.size(); ++index) {
                const Shot& shot = shots[index];
                const Vec bullet = shot.pos + shot.dir * (step * 1.2);
                const Vec bullet_before = bullet - shot.dir * 1.2;
                const double gap_to_path = segment_distance(previous - bullet_before, q - bullet);
                if (gap_to_path < .78 && clear_shot(shot.pos, bullet))
                    projectile_risk += incoming_weight * (.78 - gap_to_path) * 16.0;
                if (!direct_hits[index] && segment_distance(q - bullet_before, q - bullet) <= .42 &&
                    clear_shot(shot.pos, q) && !resource_blocks(shot.pos, q)) {
                    direct_damage += 16.0;
                    direct_hits[index] = true;
                }
            }
            for (size_t index = 0; index < artillery.size(); ++index) {
                const Artillery& shell = artillery[index];
                if (std::abs(shell.ticks - step) > 1) continue;
                mortar_damage[index] = std::max(mortar_damage[index],
                    mortar_damage_at(distance(q, shell.pos)));
            }
            if (!moved && distance(q, p) > .06) {
                // A glancing move loses to a persistent forward command on
                // the very first tick. Prefer opening a full step of space.
                const Vec other = drive_position(mark->pos, away*.25);
                clearance = segment_distance(p-mark->pos, q-other);
                moved = true;
            }
            p = q;
        }
        const double travel = distance(p, tank.pos);
        if (!moved || travel < .35) continue;
        const TowerShot shot = plan_tower_shot(p, heavy, true, 6);
        double score = 3*(start - distance(p, tower.pos)) + .7*travel;
        score -= projectile_risk;
        score += std::min(3., distance(p, mark->pos));
        if (urgent_assault_dodge) {
            // The replayed losses repeatedly stayed below one tile from the
            // scout for several reload cycles. Score separation at the end of
            // the movement horizon so a lateral step can beat a small gain
            // toward the tower while turret aim and fire remain independent.
            const double projected_gap = distance(p, mark_future);
            const double gap_gain = clamp(projected_gap - gap, -1.0, 1.8);
            score += 7.0 * gap_gain;
            score -= 5.0 * std::max(0.0, 2.0 - projected_gap);
        }
        double incoming_damage = direct_damage;
        for (double damage : mortar_damage) incoming_damage += damage;
        score -= 0.18 * std::max(0.0, incoming_damage - tank.shield_hp);
        if (clearance >= .7599) score += 4;
        if (shot.impact) score += heavy ? 5 : 9;
        if (!clear_shot(p, mark->pos)) score += 3;
        if (committed) score += 2.2*dot(dir, memory.second);
        if (score > best) { best = score; selected = dir; }
    }
    if (best <= -INF) return preferred;
    if (!committed) memory = {tick + 5, selected};
    return selected;
}
