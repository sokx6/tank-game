#pragma once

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
