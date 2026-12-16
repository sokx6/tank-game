#pragma once

// A lead beyond a wall corner assumes that the scout keeps driving out.
// If it can still reverse behind the wall, use the shield time to get a
// clear first hit. Leave a reload for the second shot before the next race.
inline bool Bot::wait_for_scout_clearance(const Tank& tank, Vec origin, const DuelShot& shot) const {
    constexpr int reload=15;
    if (tank.burst || tank.skill_ready || tank.reload>1 || tank.hp<=16 ||
        shot.impact<3 || shot.impact>4 || towers[1-side].shield<=reload+shot.impact ||
        incoming_mortar_targets(tank,4)) return false;
    for (const Tank& foe : enemies) {
        if (foe.id!=shot.target_id || foe.role!="scout" || foe.shielded ||
            !foe.reload_known || foe.reload<=shot.impact || foe.hp<=shot.damage ||
            foe.hp>2*shot.damage || foe.velocity.length()<.12) continue;
        if (clear_shot(origin,foe.pos) || clear_shot(origin,foe.pos+foe.velocity)) return false;
        for (const Shot& s : shots)
            if (segment_distance(s.pos-origin,s.pos+s.dir*3.6-origin)<.65) return false;
        return clear_shot(origin,shot.aim);
    }
    return false;
}

// When both cars reload together, the runner can reverse on release.
// Wait for one observation only if closing the gap brings the next shot
// into first-sweep range and reversing would evade the current lead.
inline bool Bot::wait_for_runner_turn(const Tank& scout, Vec origin, const DuelShot& shot) const {
    // Reload is zero when already loaded. After one wait this cannot repeat.
    if (scout.reload!=1 || scout.hp<=48 || shot.impact!=2 ||
        incoming_mortar_targets(scout,3)) return false;
    for (const Tank& runner : enemies) {
        if (runner.id!=shot.target_id || runner.role!="assault" || runner.shielded ||
            runner.hp<=shot.damage || runner.reversed || !runner.reload_known || runner.reload!=1)
            continue;
        const Vec offset=runner.pos-origin;
        const double gap=offset.length();
        const double closing=distance(scout.pos,runner.pos)-gap;
        if (closing<.12 || gap<=2.12 || gap-closing>2.12) return false;
        const Vec axis{std::cos(runner.heading),std::sin(runner.heading)};
        const double along=dot(runner.velocity,axis);
        // A changing heading makes the extrapolated lead unreliable.
        if (std::abs(along)<.18 || (runner.velocity-axis*along).length()<.015) return false;
        const Vec reverse=runner.pos-axis*(along*2.);
        const Vec aim=(shot.aim-origin).unit();
        if (!clear_path(runner.pos,reverse) || !clear_shot(origin,runner.pos) ||
            segment_distance(origin+aim*.5-reverse,origin+aim*2.9-reverse)<=.42)
            return false;
        for (const Shot& s : shots)
            if (segment_distance(s.pos-origin,s.pos+s.dir*2.4-origin)<.65) return false;
        return true;
    }
    return false;
}
