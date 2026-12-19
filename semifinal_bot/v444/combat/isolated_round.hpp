#pragma once

// Reserve the first shield for the contested crossing. A single early
// scout hit costs 16 HP. Check the observed reload and the firing line
// before attributing the shot, even if the assault is hidden in grass.
inline bool Bot::isolated_round(const Tank& scout, Vec next) const {
    if (tick > 70 || scout.hp < 149 || towers[1-side].locks < 3 ||
        shots.empty() || incoming_mortar_targets(scout,7)) return false;
    const Tank* marker = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role == "scout") marker = &foe;
        if (foe.role == "assault" && distance(foe.pos,next) < 5.5) return false;
    }
    if (!marker || !marker->reload_known || marker->reload < 11 ||
        distance(marker->pos,next) < 3.6) return false;
    // Entering a blind gap, the shared view may lose the second shooter.
    // Cover the crossing rather than trusting an apparent one-on-one.
    if (field_name == u8"拓竹·线材料仓" &&
        (std::abs(next.y - towers[side].pos.y) >= 2. ||
         !clear_path(next, marker->pos))) return false;
    int incoming = 0;
    for (const Shot& shot : shots) {
        const Vec start = shot.pos-next;
        if (segment_distance(start,start+shot.dir*4.8) > .9) continue;
        if (++incoming > 1) return false;
        const Vec travel = shot.pos-marker->pos;
        const int elapsed = 15-marker->reload;
        const double margin = .12+.365*elapsed;
        const double expected = .5+1.2*(elapsed+1);
        if ((travel-shot.dir*expected).length() > margin) return false;
    }
    return incoming == 1;
}
