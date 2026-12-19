#pragma once

// The engine cancels both moves if the swept centres ever approach within
// 0.76. A vehicle can point down an open lane yet never move when the scout
// keeps driving into its side. Evaluate both a stationary and a closing mark.
inline Vec Bot::escape_contact(const Tank& tank, Vec preferred, bool boost) {
    const bool heavy = tank.role == "heavy";
    const Tank* mark = nullptr;
    double mark_gap = INF;
    const bool assault_lane_blocked = tank.role == "assault" && preferred.length() > .1 &&
        enemy_blocks_path(tank, tank.pos + preferred.unit() * 2.5);
    for (const Tank& e : enemies) {
        const double gap = distance(tank.pos, e.pos);
        const bool close_scout = e.role == "scout" && gap < 2.15 &&
            clear_shot(tank.pos, e.pos);
        // Early league losses show the assault crossing directly into an enemy
        // tank's lane, where route planning cannot turn away until contact.
        // Only activate this for an assault whose chosen next leg is blocked.
        const bool blocking_assault_lane = assault_lane_blocked && gap < 3.8;
        if ((close_scout || blocking_assault_lane) && gap < mark_gap) {
            mark = &e;
            mark_gap = gap;
        }
    }
    if (!mark) return preferred;
    const Tower& tower = towers[1-side];
    const double start = distance(tank.pos, tower.pos);
    const Vec away = (tank.pos - mark->pos).unit();
    const double gap = distance(tank.pos, mark->pos);
    auto& memory = slip_memory[tank.id];
    const bool committed = memory.first >= tick && tick > 0;
    const bool open = plan_tower_shot(tank.pos, heavy, true).impact;
    if (open && !heavy && tank.reload <= 1 && !tower.shield) return preferred;
    if (!committed && stalled_ticks[tank.id] < 2 && gap > 1.2 && !assault_lane_blocked &&
        (open || dot(mark->velocity, away) < .08)) return preferred;
    // No progress near a pursuer may be an intentional hold at a full
    // damage station. Do not leave a clear shot during the next unlock.
    if (open && tower.shield > 0 && tower.shield <= 11 && tank.reload <= 2)
        return preferred;
    const double speed = next_move_speed(tank, boost);
    double best = -INF;
    Vec selected;
    for (int i = -2; i < 32; ++i) {
        Vec dir = i == -2 ? preferred : i == -1 ? away :
            Vec{std::cos(PI*i/16), std::sin(PI*i/16)};
        if (dir.length() < .1) continue;
        Vec p = tank.pos;
        double h = tank.heading;
        double clearance = 0;
        bool moved = false;
        for (int step = 1; step <= 8; ++step) {
            const Vec q = drive_position(p, drive_step(dir, h, std::max(2.5, speed - .05625*(step-1))));
            bool blocked = false;
            for (const auto* group : {&allies, &enemies}) {
                for (const Tank& other : *group) {
                    if (other.id == tank.id) continue;
                    if (segment_distance(p-other.pos, q-other.pos) < .7599) blocked = true;
                }
            }
            if (blocked) break;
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
        score += std::min(3., distance(p, mark->pos));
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
