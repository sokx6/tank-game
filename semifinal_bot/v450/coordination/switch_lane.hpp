#pragma once

// Use shared sight when the opposing runner takes the other side of a
// gap. Move to the mouth of its lane on the home side, before we become
// committed to a different bridge. Do not require a clear firing line.
inline bool Bot::switch_lane(const Tank& scout, Vec& goal, ScoutCover& chase) {
    const Tower& tower = towers[1-side];
    const Vec home = towers[side].pos;
    if (tick < 32 || tick > 128 || scout.hp <= 48 || tower.locks < 2 ||
        (runner_close >= 0 && tick - runner_close < 30)) return false;
    const auto ready = plan_tower_shot(scout.pos,false,true);
    if (ready.impact && tower.shield <= ready.impact && scout.reload <= 2 &&
        tower.hp - 75*tower.locks <= 10) return false;
    bool supported = false;
    for (const Tank& ally : allies)
        if (ally.role == "assault" && ally.hp > 16) supported = true;
    if (!supported) return false;
    const Tank* runner = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role == "assault") runner = &foe;
    const bool tracking = tick - switch_seen <= 13;
    if (switch_start >= 0 && (!tracking || tick - switch_start >= 64)) return false;
    if (!runner && !tracking) return false;
    if (runner) {
        const Vec offset = runner->pos-scout.pos;
        const Vec inward = home-runner->pos;
        const double gap = offset.length();
        if (runner->shielded || gap < 3.1 || inward.length() > 22. ||
            inward.length() < 6. || dot(runner->velocity,inward.unit()) < -.12) return false;
        // On the warehouse map the long horizontal partition separates
        // the two approaches. Crossing it after the runner can already
        // shoot leaves the direct lane and the mortar unopposed.
        if (field_name == u8"拓竹·线材料仓" && !clear_path(scout.pos,runner->pos)) {
            const double intercept = std::max(0.,gap-2.)/.3625;
            const double fire = std::max(double(runner->reload),
                                         (inward.length()-13.85)/.25);
            if (intercept > fire) {
                switch_seen = -100;
                return false;
            }
        }
        if (!tracking) {
            if (tick > 85 || std::abs(offset.y) < 6. ||
                std::abs(scout.pos.y-home.y) < 2. ||
                (scout.pos.y-home.y)*inward.y <= 0 ||
                std::abs(inward.y) < 2. || gap > 18.) return false;
            if (ready.impact) return false;
            switch_start = tick;
        }
        // A turn at a wall invalidates a straight extrapolation. Stop
        // at the last reachable projection and cut in toward the tower.
        switch_seen = tick;
        Vec projected = runner->pos;
        for (int t : {20,16,12,8,4}) {
            const Vec p = runner->pos+runner->velocity*t;
            if (clear_path(runner->pos,p)) { projected=p; break; }
        }
        const Vec shoulder = projected+inward.unit()*1.1;
        switch_target = clear_path(projected,shoulder) ? shoulder : projected;
    }
    if (distance(scout.pos,switch_target)<.65) return false;
    if (clear_path(scout.pos,switch_target)) {
        switch_goal = switch_target;
        switch_turn = -100;
    } else if (tick-switch_turn >= 4 || distance(scout.pos,switch_goal) < .35 ||
               !clear_path(scout.pos,switch_goal)) {
        if (!runner) return false;
        std::vector<int> gates;
        switch_goal = route(scout,runner,{},gates,&switch_target);
        switch_turn = tick;
    }
    if (distance(scout.pos,switch_goal)<.12) return false;
    if (runner) chase = {runner,switch_goal};
    else goal = switch_goal;
    return true;
}
