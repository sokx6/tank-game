#pragma once

#include "../bot.hpp"

namespace zcy {

// Meet a crossing assault on its inside shoulder. Steering around the
// runner as if it were a static obstacle lets it pass between reloads.
inline ScoutCover Bot::shadow_turn(const Tank& scout) {
    const auto& tower = towers[1-side];
    if (tick < 35 || tick > 160 || tower.locks < 2 || scout.hp <= 48 ||
        plan_tower_shot(scout.pos,false,true).impact) return {};
    if (!scout.shielded && !scout.skill_ready) {
        if (incoming_mortar_targets(scout,5)) return {};
        for (const Shot& shot : shots) {
            const Vec delta = shot.pos - scout.pos;
            if (segment_distance(delta,delta+shot.dir*3.6) < 1.) return {};
        }
    }
    for (const Tank& foe : enemies) {
        if (foe.role != "assault" || foe.shielded) continue;
        const Vec home = towers[side].pos - foe.pos;
        const Vec offset = scout.pos - foe.pos;
        const double gap = offset.length();
        if (gap > 4.8 || home.length() > 19 || home.length() < 9 ||
            dot(foe.velocity,home.unit()) < -.09 || !clear_shot(scout.pos,foe.pos) ||
            resource_blocks(scout.pos,foe.pos)) continue;
        if (tracked_sieger == foe.id && tick-last_contact <= 6 && tick-last_progress > 30) continue;
        Vec point;
        bool reachable = false;
        // Intercept the first reachable point on the visible lane. Do not
        // project through a wall or ask for a turn through a teammate.
        const double speed = next_move_speed(scout,false);
        for (int dt = 1; dt <= 10; ++dt) {
            const Vec pos = foe.pos + foe.velocity*dt;
            if (!clear_path(foe.pos,pos)) break;
            const Vec inside = pos + home.unit()*std::min(.65,std::max(0.,gap-1.4));
            Vec target = clear_path(pos,inside) ? inside : pos;
            if (!clear_path(scout.pos,target)) continue;
            const double length = distance(scout.pos,target);
            if (length < .1) continue;
            point = target;
            reachable = true;
            if (length <= .95 + speed*.1*dt) break;
        }
        if (!reachable) continue;
        bool occupied = false;
        for (const auto& ally : allies) {
            if (ally.id == scout.id) continue;
            if (segment_distance(scout.pos-ally.pos,point-ally.pos) < .8) occupied = true;
        }
        if (occupied) return {};
        if (tracked_sieger != foe.id || tick-last_contact > 5 || foe.hp < tracked_health)
            last_progress = tick;
        tracked_sieger = foe.id;
        tracked_health = foe.hp;
        runner_seen = last_contact = pin_tick = tick;
        if (gap < 3.2) runner_close = tick;
        return {&foe,point};
    }
    return {};
}

}  // namespace zcy
