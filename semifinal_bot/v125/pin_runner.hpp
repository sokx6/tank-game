#pragma once

// If the scout owns the inside of a choke, drive into the meeting point.
// The simultaneous movement rule stops both vehicles on contact. Pin only
// when that denies a shot or keeps the runner outside tower range.
inline ScoutCover Bot::pin_runner(const Tank& scout) const {
    if (scout.hp <= 24 && !scout.shielded && !scout.skill_ready) return {};
    const Tower& home = towers[side];
    for (const Tank& e : enemies) {
        if (e.role != "assault" || e.shielded) continue;
        const Vec to_home = home.pos - e.pos;
        const double reach = to_home.length();
        const Vec rel = scout.pos - e.pos;
        const double gap = rel.length();
        if (gap > 2.35 || reach > 20 || !clear_shot(scout.pos, e.pos)) continue;
        const Vec forward = to_home.unit();
        const double along = dot(rel, forward);
        const double across = std::abs(rel.x*forward.y - rel.y*forward.x);
        const bool outside = reach > 13.85;
        if (!outside && (along < .45 || across > .45)) continue;
        if (outside && along < -.25 && gap > 1.25) continue;
        // Only force contact in a narrow passage. In the open the scout
        // needs its lateral dodge against a double shot.
        const Vec across_lane{-forward.y, forward.x};
        const Vec entry = e.pos + forward * .8;
        const bool left = clear_path(e.pos, entry + across_lane * 1.35);
        const bool right = clear_path(e.pos, entry - across_lane * 1.35);
        if (left && right) continue;
        if (gap > 1.45 && (left || right)) continue;
        if (scout.hp <= 48 && e.hp > 48 && !scout.shielded && !scout.skill_ready) continue;
        if (gap <= 1.02) return {&e, e.pos};
        const Vec target = e.pos + e.velocity * std::min(4., 2.5*(gap-.75)) + forward*.68;
        if (!clear_path(scout.pos, target) || distance(scout.pos, target) < .1) continue;
        return {&e, target};
    }
    return {};
}
