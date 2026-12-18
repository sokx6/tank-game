#pragma once

#include "../bot.hpp"

namespace zcy {

// A lone heavy needs three hits to break each 75 HP section. When our
// assault drops on entry, keep the scout near the front for the two extra
// hits we need alongside two full blasts. Avoid a long chase back home.
inline bool Bot::replace_early_loss(const Tank& scout, const Tank* assault) {
    const Tower& target = towers[1-side];
    if (assault || !target.locks || scout.hp <= 32 || tick < 50) return false;
    const bool committed = tick < relief_until;
    if (!committed && (relief_until >= 0 || tick > 145 || target.locks != 3 ||
        distance(scout.pos,target.pos) > 20.5)) return false;
    bool supported = false;
    for (const auto& ally : allies) {
        if (ally.role != "heavy" || ally.hp <= 16) continue;
        supported = plan_tower_shot(ally.pos,true,false).impact > 0;
    }
    if (!supported) return false;
    for (const auto& enemy : enemies) {
        if (enemy.shielded || enemy.role == "scout") continue;
        const double gap = distance(enemy.pos,scout.pos);
        if (gap < 3.5 && clear_shot(scout.pos,enemy.pos) &&
            (enemy.hp <= 32 || (enemy.role == "assault" && gap < 1.8))) return false;
    }
    if (!committed) {
        if (tick - last_contact <= 4 && tick - last_progress <= 12) return false;
        relief_until = tick + 60;
    }
    return true;
}

}  // namespace zcy
