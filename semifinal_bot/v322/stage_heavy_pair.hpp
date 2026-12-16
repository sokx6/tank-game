#pragma once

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
