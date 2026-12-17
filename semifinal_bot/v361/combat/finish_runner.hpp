#pragma once

#include "../bot.hpp"

namespace zcy {

// A damaged runner can turn across the scout's bow and reach our tower
// during the next reload. Follow the turn for at most two firing windows.
// Do not give up the final tower push or chase a retreating vehicle.
inline ScoutCover Bot::finish_runner(const Tank& scout) {
    const Tower& home = towers[side];
    const Tower& target = towers[1-side];
    if (!target.locks || tick > 180 || scout.hp <= 32 || incoming_mortar_targets(scout,5))
        return {};
    for (const Tank& foe : enemies) {
        if (foe.role != "assault" || foe.hp > 32 || foe.shielded) continue;
        const double gap = distance(foe.pos,scout.pos);
        const Vec to_home = home.pos-foe.pos;
        const bool following = pursuit_seen == tick-1;
        if (gap > (following ? 6.0 : 3.6) || to_home.length() > 15.0 ||
            dot(foe.velocity,to_home.unit()) < -.08 ||
            !clear_shot(scout.pos,foe.pos) || resource_blocks(scout.pos,foe.pos)) continue;
        if (!following) {
            if (tick < pursuit_until + 18 || tick-last_contact > 9 ||
                tracked_sieger != foe.id) continue;
        }
        if (following && tick >= pursuit_until) return {};
        // Lead the runner around the inside of the turn without driving
        // through a wall or an ally. Recompute the leg from fresh vision.
        Vec waypoint = foe.pos;
        const int horizon = std::min(6,std::max(1,int((gap-.8)*4)));
        for (int dt=horizon;dt>0;--dt) {
            const Vec p = foe.pos + foe.velocity*dt;
            if (clear_path(foe.pos,p) && clear_path(scout.pos,p)) {
                waypoint = p;
                break;
            }
        }
        if (!clear_path(scout.pos,waypoint)) {
            // A gap in the floor blocks movement but leaves the target
            // visible. Track from the near bank while the gun reloads.
            Vec lead = foe.pos + foe.velocity*horizon;
            if (!clear_path(foe.pos,lead)) lead = foe.pos;
            double best = INF;
            for (int i=0; i<16; ++i) {
                Vec p = scout.pos + Vec{std::cos(i*PI/8),std::sin(i*PI/8)}*.75;
                if (!clear_path(scout.pos,p) || !clear_shot(p,lead) ||
                    resource_blocks(p,lead) || enemy_blocks_path(scout,p)) continue;
                double cost = distance(lead,p) + .4*distance(foe.pos,p);
                if (cost < best) { best = cost; waypoint = p; }
            }
            if (best == INF) continue;
        }
        for (const Tank& ally : allies)
            if (ally.id != scout.id &&
                segment_distance(scout.pos-ally.pos,waypoint-ally.pos) < .8) return {};
        for (const Shot& shot : shots) {
            const Vec delta = shot.pos-scout.pos;
            if (!scout.shielded && !scout.skill_ready &&
                segment_distance(delta,delta+shot.dir*2.4) < .9) return {};
        }
        if (!following)
            pursuit_until = tick + std::max(1,scout.reload) + (foe.hp > 16 ? 15 : 0) + 5;
        if (foe.hp < tracked_health) last_progress = tick;
        tracked_health = foe.hp;
        tracked_sieger = foe.id;
        pin_tick = pursuit_seen = last_contact = runner_seen = tick;
        return {&foe,waypoint};
    }
    return {};
}

}  // namespace zcy
