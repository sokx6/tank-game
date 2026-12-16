#pragma once

// A returning assault often crosses a full-health mortar on its way
// back to the last tower phase. A single hit costs one reload. The
// second would consume the skill for the entire remaining race.
inline bool Bot::save_last_burst(const Tank& tank, const DuelShot& shot) const {
    const Tower& target = towers[1-side];
    if (tank.role != "assault" || tank.hp <= 24 || target.locks ||
        target.hp <= 16 || !shot.damage || shot.target_id < 0) return false;
    for (const auto& foe : enemies) {
        if (foe.id != shot.target_id || foe.hp <= 2*shot.damage) continue;
        // Don't give up a way out of an actual blockade.
        if (stalled_ticks.count(tank.id) && stalled_ticks.at(tank.id) >= 4 &&
            distance(tank.pos,foe.pos) < 1.6) return false;
        return distance(foe.pos,tank.pos) > 2.1 || foe.role == "heavy";
    }
    return false;
}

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
