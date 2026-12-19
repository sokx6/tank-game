#pragma once

inline bool Bot::cover_aim(Vec origin, const Rect& rect, bool heavy, Vec& aim) const {
    aim = {clamp(origin.x, rect.x + 0.24, rect.x + rect.w - 0.24),
           clamp(origin.y, rect.y + 0.24, rect.y + rect.h - 0.24)};
    double gap = distance(origin, aim);
    if (heavy) return gap >= 1 && gap <= 9;
    if (gap > 12.5) return false;
    for (const Rect& wall : walls) {
        if (wall.x == rect.x && wall.y == rect.y && wall.w == rect.w && wall.h == rect.h) continue;
        if (segment_intersects(origin, aim, wall)) return false;
    }
    return true;
}

inline const Cover* Bot::opening_shot(const Tank& tank, Vec origin, Vec& target) const {
    if (covers.empty() || tank.role == "scout") return nullptr;
    bool heavy = tank.role == "heavy";
    const Cover* result = nullptr;
    double maximum = -INF;
    for (size_t i = 0; i < covers.size(); ++i) {
        const Cover& cover = covers[i];
        double demand = 0;
        for (const Tank& ally : allies) {
            auto plan = route_covers.find(ally.id);
            if (plan == route_covers.end()) continue;
            auto found = std::find(plan->second.begin(), plan->second.end(), int(i));
            if (found != plan->second.end()) demand += found == plan->second.begin() ? 2.0 : 1.0;
        }
        Vec aim;
        if (demand == 0 || !cover_aim(origin, cover.rect, heavy, aim)) continue;
        double score = 2.0 * demand - distance(origin, aim) * 0.1;
        // The assault can take the near panel while the heavy shoots over it at the far panel.
        if (heavy) {
            for (const Tank& ally : allies) {
                Vec direct;
                if (ally.role == "assault" && ally.reload <= 8 &&
                    (ally.skill_ready || cover.hp <= 24) && cover_aim(ally.pos, cover.rect, false, direct))
                    score -= 12;
            }
        }
        if (score > maximum) { maximum = score; result = &cover; target = aim; }
    }
    return result;
}

inline void Bot::check_hidden_blocker(const Tank& tank) {
    if (tank.role != "assault" || grass.empty() || assault_intent.tick != tick - 1 ||
        distance(assault_intent.start, tank.pos) > 0.02 ||
        distance(assault_intent.start, assault_intent.end) < 0.12) return;
    for (const auto* group : {&allies, &enemies}) {
        for (const auto& other : *group) {
            if (other.id != tank.id && distance(assault_intent.end, other.pos) < 1.05) return;
        }
    }
    const Vec directed = (assault_intent.end - tank.pos).unit();
    double best = INF;
    for (const auto& enemy : last_seen_enemy) {
        const History& seen = enemy.second;
        if (seen.tick >= tick || tick - seen.tick > 24 ||
            distance(seen.pos, tank.pos) > 2.0) continue;
        for (const Rect& patch : grass) {
            Vec estimate = tank.pos + directed * 0.86;
            estimate.x = clamp(estimate.x, patch.x + 0.01, patch.x + patch.w - 0.01);
            estimate.y = clamp(estimate.y, patch.y + 0.01, patch.y + patch.h - 0.01);
            const double error = distance(estimate, seen.pos);
            if (error > std::min(1.6, (tick - seen.tick) * 0.37) ||
                distance(estimate, assault_intent.end) > 0.77 || distance(estimate, tank.pos) < 0.74 ||
                !free_point(estimate) || !clear_shot(tank.pos, estimate) || error >= best) continue;
            best = error;
            hidden_contact = estimate;
            last_hidden_contact = tick;
        }
    }
    // A stationary guard can be hidden from the start. Repeated failed
    // legal steps give a contact region even with no last sighting.
    if (best != INF) return;
    if (stalled_ticks[tank.id] >= 5 &&
        !plan_tower_shot(tank.pos, false, true).impact) {
        for (const Rect& patch : grass) {
            Vec estimate = tank.pos + directed * 0.84;
            estimate.x = clamp(estimate.x, patch.x + 0.01, patch.x + patch.w - 0.01);
            estimate.y = clamp(estimate.y, patch.y + 0.01, patch.y + patch.h - 0.01);
            const double gap = distance(estimate, tank.pos);
            const double step_gap = distance(estimate, assault_intent.end);
            if (gap < 0.755 || step_gap >= 0.76 || step_gap >= best ||
                !free_point(estimate) || !clear_shot(tank.pos, estimate) ||
                resource_blocks(tank.pos, estimate)) continue;
            best = step_gap;
            hidden_contact = estimate;
            last_hidden_contact = tick;
        }
    }
    if (last_hidden_contact != tick || tick < detour_until) return;
    const Vec forward = (towers[1-side].pos - tank.pos).unit();
    const Vec toward = (hidden_contact - tank.pos).unit();
    const Vec across{-toward.y, toward.x};
    double best_exit = -INF;
    for (double sign : {-1., 1.}) {
        for (double lead : {0.0, -0.2, -0.35, 0.25}) {
            const Vec corner = tank.pos + across * (sign * 1.12) + toward * lead;
            const Vec exit = corner + forward * 0.65;
            if (!clear_path(tank.pos, corner) || !clear_path(corner, exit)) continue;
            const double clearance = segment_distance(corner - hidden_contact, exit - hidden_contact);
            if (clearance < 0.88 ||
                segment_distance(tank.pos - hidden_contact, corner - hidden_contact) < 0.76) continue;
            const double quality = dot(exit - tank.pos, forward) + 0.6 * clearance;
            if (quality > best_exit) {
                best_exit = quality;
                hidden_detour = corner;
                detour_until = tick + 10;
            }
        }
    }
}
