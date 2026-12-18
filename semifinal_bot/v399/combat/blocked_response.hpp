#pragma once

#include "../bot.hpp"

namespace zcy {

// Find a usable shot on the push when both the current position and the
// next leg have no sight of the tower. The turret turns during travel.
// Don't spend a reload on a decoy when the lane can open in that time.
inline DuelShot Bot::blocked_response(const Tank& tank, Vec origin, Vec waypoint) const {
    const Tower& tower = towers[1-side];
    if (tank.burst || tank.reload > 4 || tank.hp >= 100 || tower.locks < 2 ||
        enemies.empty() || plan_tower_shot(origin,false,false).impact) return {};
    const Tank* pursuer = nullptr;
    DuelShot response;
    double best = INF;
    for (const Tank& other : enemies) {
        const double range = distance(origin,other.pos);
        if (other.shielded || other.role == "heavy" || range > 4.2 ||
            !clear_shot(origin,other.pos)) continue;
        const DuelShot hit = duel_shot(tank,origin,other);
        if (!hit.impact || hit.impact > 6) continue;
        // When two enemies are alongside us prefer the one able to do
        // 24 per hit, provided we can actually rotate the gun in time.
        const double cost = hit.impact + .4*range - (other.role == "assault" ? 3. : 0.);
        if (cost < best) { response=hit; best=cost; pursuer=&other; }
    }
    if (!pursuer) return {};
    const int until_hit = pursuer->reload_known ? std::max(1,pursuer->reload) : 1;
    const bool lethal = tank.hp <= (pursuer->role=="assault" ? 24. : 16.);
    const bool urgent = lethal && until_hit <= 10;
    const Vec step = (waypoint-origin).unit();
    const double stride = std::max(2.5,tank.speed)*.1;
    for (int i=1; i<=15; ++i) {
        const Vec p = origin + step*(stride*i);
        if (!clear_path(origin,p)) break;
        if (plan_tower_shot(p,false,false).impact && (!urgent || i <= until_hit))
            return {};
    }
    if (!urgent) {
        // The way out may be beside us even when the waypoint points at a
        // wall. Check corners on both sides before committing to the duel.
        for (double radius : {1.,2.,3.5}) {
            for (int j=0; j<12; ++j) {
                const Vec p=origin+Vec{std::cos(j*PI/6),std::sin(j*PI/6)}*radius;
                if (clear_path(origin,p) && plan_tower_shot(p,false,false).impact)
                    return {};
            }
        }
    }
    return response;
}

}  // namespace zcy
