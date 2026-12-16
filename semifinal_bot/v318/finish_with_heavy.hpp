#pragma once

// Two full heavy hits leave 11 HP. Preserve two scout hits on the last
// shield instead of spending a reload on a runner moving away from the tower.
inline bool Bot::finish_with_heavy(const Tank& scout, const Tank* runner, Vec& lane) {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.hp <= 10 || scout.hp <= 32 ||
        (runner && distance(runner->pos,tower.pos) < 16.) ||
        incoming_mortar_targets(scout,6)) return false;
    const Tank* heavy = nullptr;
    for (const auto& ally : allies)
        if (ally.role == "heavy" && ally.hp > 32 && distance(ally.pos,tower.pos) <= 9.5)
            heavy = &ally;
    if (!heavy) return false;
    const bool following = tick <= siege_pair_end && tick - siege_pair_tick <= 10;
    if (!following && (!tower.shield || tower.shield > 23 || heavy->reload > tower.shield+6))
        return false;
    for (const auto& shot : shots) {
        const Vec p = shot.pos - scout.pos;
        // A stopped scout needs no allowance for its own next step.
        // Resume ordinary evasion if the actual lane intersects our hull.
        const double clearance = following && tower.hp <= 43 ? .62 : 1.1;
        if (segment_distance(p,p+shot.dir*4.8) < clearance) return false;
    }
    for (const auto& foe : enemies) {
        if (!clear_shot(scout.pos,foe.pos)) continue;
        if ((!following && distance(foe.pos,scout.pos) < 1.8) || (foe.hp <= 16 && !foe.shielded &&
            distance(foe.pos,scout.pos) < 4.)) return false;
    }
    const TowerShot current = plan_tower_shot(scout.pos,false,true);
    // A crossing defender can temporarily cover the rim. If the terrain
    // itself blocks the tower, leave all movement and target choice alone.
    const int flight = current.impact ? current.impact :
        plan_tower_shot(scout.pos,false,false).impact;
    if (!flight) return false;
    // The scout is already on a clear lane. Do not launch an escort shot
    // if the reload would push its next tower hit past shield expiry.
    if (!following) {
        const int release = std::max(1, tower.shield - flight + 1);
        if (release > 15 || scout.reload > release) return false;
        siege_pair_end = tick + tower.shield + 31;
    }
    lane = scout.pos;
    return true;
}
