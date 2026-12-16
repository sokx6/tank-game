#pragma once

// With the runner still returning, count the scout hits that can land
// before the heavy reloads. Avoid a weak first hit that leaves the tower
// waiting for a second heavy round. Bound the wait if a corner stops us.
inline bool Bot::sync_with_scout(const Tank& tank, Vec origin, const TowerShot& hit) {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.shield || tank.hp <= 32 || towers[side].hp <= 32 ||
        tower.hp <= 32 || tower.hp > 62 || incoming_mortar_targets(tank,8) ||
        stalled_ticks[tank.id] > 2) return false;
    const Tank* scout = nullptr;
    for (const Tank& ally : allies) {
        if (ally.role == "assault" && distance(ally.pos,tower.pos)<18.) return false;
        if (ally.role == "scout") scout = &ally;
    }
    if (!scout || scout->hp <= 32 || !scout->reload_known) return false;
    for (const Tank& foe : enemies)
        if (distance(foe.pos,origin)<6. || distance(foe.pos,scout->pos)<6.) return false;
    const auto direct = plan_tower_shot(scout->pos,false,true);
    if (!direct.impact) return false;
    double left = tower.hp;
    for (const auto& round : tower_rounds)
        if (round.arrival > tick) left -= round.damage;
    // A second heavy hit takes at least 35 + 5 ticks from this release.
    int due = std::max(1,scout->reload) + direct.impact - 1;
    while (due < 41 && left > 32.) { left -= 10; due += 15; }
    const double damage = mortar_damage_at(distance(hit.aim,tower.pos));
    if (left > 32. || damage >= left || distance(origin,tower.pos) >=
        distance(tank.pos,tower.pos)-.025) return false;
    if (scout_sync_deadline < 0) scout_sync_deadline = tick+10;
    return tick < scout_sync_deadline;
}

// On the last shield, start the 35-tick reload while the first hit is
// still travelling. A second hit from close range then arrives earlier.
// Stay on the current line only if it already gives full damage and
// there's room to close in before the next release.
inline bool Bot::stage_heavy_pair(const Tank& heavy) const {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.shield < 7 || tower.hp <= 32 ||
        heavy.hp <= 16 || incoming_mortar_targets(heavy,6)) return false;
    const double gap = distance(heavy.pos,tower.pos);
    if (gap <= 4.5 || gap > 9.48) return false;
    const TowerShot opening = plan_tower_shot(heavy.pos,true,true);
    const int release = tower.shield - opening.impact + 1;
    if (release < std::max(1,heavy.reload) ||
        mortar_damage_at(distance(opening.aim,tower.pos)) < 32.) return false;

    // A nearer stationary ally, a wall or a pursuing opponent can prevent
    // the second, short flight. Keep the regular movement in those cases.
    const Vec inward = (tower.pos-heavy.pos).unit();
    const Vec station = tower.pos-inward*4.45;
    if (!clear_path(heavy.pos,station)) return false;
    for (const auto& ally : allies)
        if (ally.id != heavy.id &&
            segment_distance(heavy.pos-ally.pos,station-ally.pos) < .82) return false;
    for (const auto& foe : enemies)
        if (distance(foe.pos,heavy.pos) < 5.5 && clear_shot(heavy.pos,foe.pos))
            return false;
    for (const auto& shot : shots) {
        const Vec p = shot.pos-heavy.pos;
        if (segment_distance(p,p+shot.dir*6.) < 1.4) return false;
    }
    const TowerShot follow = plan_tower_shot(station,true,false);
    return opening.impact > follow.impact;
}
