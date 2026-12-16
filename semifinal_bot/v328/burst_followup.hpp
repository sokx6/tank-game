#pragma once

// A passing assault on the way to our tower can be out of reach at the
// next normal reload. Check both shots against the selected vehicle ID.
inline bool Bot::finish_crossing_runner(const Tank& tank, Vec origin, const DuelShot& shot) const {
    if (tank.role != "assault" || tank.burst || !shot.impact || shot.impact > 3 ||
        shot.damage <= 0 || plan_tower_shot(origin,false,false).impact) return false;
    for (const Tank& foe : enemies) {
        if (foe.id != shot.target_id || foe.shielded || foe.role != "assault" ||
            foe.hp <= shot.damage || foe.hp > 2*shot.damage || distance(foe.pos,origin)>3.6)
            continue;
        const Vec home = towers[side].pos-foe.pos;
        if (dot(home.unit(),foe.velocity) < -.06 || resource_blocks(origin,shot.aim,.02)) return false;
        const Vec follow = foe.pos+foe.velocity*(shot.impact+3);
        return clear_shot(origin,follow) && !resource_blocks(origin,follow,.02);
    }
    return false;
}

// A burst launches its follow-up after three ticks using the current barrel
// direction. Its ordinary reload must not switch this shot back to the tower.
inline bool Bot::follow_burst_target(const Tank& tank, Vec origin, DuelShot& shot) const {
    if (tank.role != "assault" || tank.burst <= 0 || burst_target.enemy < 0 ||
        burst_target.until != tick + tank.burst) return false;
    for (const Tank& enemy : enemies) {
        if (enemy.id != burst_target.enemy) continue;
        if (enemy.shielded) return false;
        const DuelShot candidate = duel_shot(tank, origin, enemy);
        if (!candidate.impact) return false;
        shot = candidate;
        return true;
    }
    // A destroyed or unseen target does not keep the barrel on an old point.
    // Keep the normal tower, gate and visible-target selection in that case.
    return false;
}
