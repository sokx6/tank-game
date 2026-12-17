#pragma once

#include "../bot.hpp"

namespace zcy {

// A shell grazing the outer splash radius may miss a runner that slows
// before a bend. Keep tracking for up to two moves while both vehicles
// converge. Do not delay a tower shot, a lethal hit or a multi-target hit.
inline bool Bot::refine_crossing_shot(const Tank& heavy, Vec origin, DuelShot& shot) {
    if (towers[1-side].hp<300 || heavy.hp<=48 ||
        distance(origin,towers[1-side].pos)<9.5+29*.25 ||
        incoming_mortar_targets(heavy,6)) return false;
    const bool pending=tick<=crossing_deadline;
    for (const Tank& runner : enemies) {
        if (runner.role!="assault" || runner.shielded ||
            runner.id!=(pending ? crossing_target : shot.target_id)) continue;
        if (pending) {
            const auto fresh=duel_shot(heavy,origin,runner);
            if (!fresh.impact || fresh.damage<=0) return false;
            shot=fresh;
        }
        if (shot.impact!=11 || shot.damage>=runner.hp || shot.total_damage>shot.damage ||
            shot.damage>18.5 || dot(runner.velocity,(origin-runner.pos).unit())<.1 ||
            dot(heavy.velocity,(runner.pos-origin).unit())<.1 ||
            (pending && tick==crossing_deadline)) return false;
        if (!pending) {
            crossing_target=runner.id;
            crossing_deadline=tick+2;
        }
        return true;
    }
    return false;
}

// Two rounds now and one after reloading can cover a crossing before
// the runner escapes. A single now plus the normal reload cannot.
inline bool Bot::burst_before_pass(const Tank& tank, Vec origin, const DuelShot& shot) const {
    if (tank.role!="assault" || tank.burst || tank.hp<=48 || tick>120 ||
        !shot.impact || shot.impact>4 || shot.damage<=0 ||
        towers[1-side].locks!=3 || plan_tower_shot(origin,false,false).impact) return false;
    for (const Tank& runner : enemies) {
        if (runner.id!=shot.target_id || runner.role!="assault" || runner.shielded ||
            runner.hp<=2*shot.damage || runner.hp>3*shot.damage) continue;
        const Vec gap=runner.pos-origin;
        const Vec axis=gap.unit();
        if (gap.length()>5.5 || dot(runner.velocity,axis)>-.13 ||
            dot(runner.velocity,(towers[side].pos-runner.pos).unit())<.08) return false;
        const Vec pair=runner.pos+runner.velocity*(shot.impact+3);
        const Vec next=runner.pos+runner.velocity*18;
        if (!clear_shot(origin,pair) || resource_blocks(origin,pair,.02) ||
            !clear_shot(origin,next) || resource_blocks(origin,next,.02)) return false;
        for (const Tank& ally : allies)
            if (ally.role=="scout" && distance(ally.pos,runner.pos)<5.) return false;
        return true;
    }
    return false;
}

}  // namespace zcy
