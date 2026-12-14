#pragma once

// At contact, driving into a head-on runner can stop both vehicles.
// Don't force contact if we would have to run after the assault or the
// two vehicles are already crossing on different sides of the lane.
inline ScoutCover Bot::pin_runner(const Tank& scout) {
    const Tower& target = towers[1-side];
    if (target.locks == 0 || tick > 200 || !artillery.empty() || !shots.empty()) return {};
    if (scout.hp <= 24 && !scout.skill_ready && !scout.shielded) return {};
    const double phase = target.hp - 75 * target.locks;
    if (phase <= 10 && scout.reload <= 2) {
        const auto shot = plan_tower_shot(scout.pos, false, true);
        if (shot.impact && shot.impact >= target.shield) return {};
    }
    for (const auto& foe : enemies) {
        if (foe.role != "assault" || foe.shielded) continue;
        const Vec home = towers[side].pos - foe.pos;
        const Vec offset = scout.pos - foe.pos;
        const double gap = offset.length();
        if (gap > 2.65 || home.length() > 20.5 || !clear_shot(scout.pos, foe.pos) ||
            resource_blocks(scout.pos, foe.pos, .04)) continue;
        const double lead = dot(offset.unit(), home.unit());
        if (lead < .72) continue;
        const double separation = dot(foe.velocity, offset.unit());
        const Vec axis{std::cos(foe.heading), std::sin(foe.heading)};
        if (separation < -.04 ||
            (separation < .08 && (gap > 1.28 || std::abs(dot(axis,offset.unit())) < .72))) continue;
        const Vec cross = foe.velocity - offset.unit() * separation;
        if (cross.length() > .145) continue;
        Vec point = foe.pos;
        const Vec predicted = foe.pos + cross * clamp(2*(gap-.7), 1., 3.);
        if (clear_path(foe.pos, predicted) && clear_path(scout.pos, predicted)) point = predicted;
        if (!clear_path(scout.pos, point)) continue;
        for (const auto& ally : allies)
            if (ally.id != scout.id &&
                segment_distance(scout.pos - ally.pos, point - ally.pos) < .8) return {};
        if (tracked_sieger != foe.id || tick - last_contact > 5 || foe.hp < tracked_health)
            last_progress = tick;
        if (tick - last_progress > 32) continue;
        tracked_sieger = foe.id;
        tracked_health = foe.hp;
        runner_seen = runner_close = last_contact = pin_tick = tick;
        return {&foe, point};
    }
    return {};
}
