#pragma once

#include "../bot.hpp"

namespace zcy {

// While reloading in an established tower lane, use a visible repair
// within the lane if it can be reached without losing a tower shot.
// Do not leave the lane, break a burst or cross an enemy to reach it.
inline Vec Bot::lane_step(const Tank& tank, Vec drive, bool boost) const {
    if (tank.hp > 80 || tank.reload < 4 || tank.burst || towers[1-side].locks == 0)
        return drive;
    const bool mortar = tank.role == "heavy";
    const Tower& tower = towers[1-side];
    const TowerShot now = plan_tower_shot(tank.pos,mortar,true);
    if (!now.impact) return drive;
    for (Vec pack : lane_packs) {
        const double gap = distance(pack,tank.pos);
        if (gap > 3.55 || gap <= 1.2) continue;
        const Vec axis = (pack-tank.pos).unit();
        if (dot(axis,(tower.pos-tank.pos).unit()) < 0.) continue;
        double yaw = tank.heading;
        Vec p = tank.pos;
        const double speed = next_move_speed(tank,boost);
        for (int j=1; j<=std::min(tank.reload-1,10); ++j) {
            const Vec q = drive_position(p,drive_step(axis,yaw,std::max(2.5,speed-.05625*(j-1))));
            if (distance(q,tower.pos) > (mortar ? 9.49 : 13.60)) break;
            bool blocked = false;
            for (const auto* units : {&allies,&enemies})
                for (const Tank& other : *units) {
                    if (other.id == tank.id) continue;
                    Vec delta = other.velocity * std::min(4,j);
                    if (segment_distance(p-other.pos,q-other.pos) < .8 ||
                        distance(q,other.pos+delta) < .85) blocked = true;
                }
            if (blocked) break;
            const auto shot = plan_tower_shot(q,mortar,true,j);
            if (!shot.impact || shot.impact > now.impact+1) break;
            if (distance(q,pack) <= 1.17) {
                // Compare both launch positions at reload completion. A
                // delay of one frame can cost a close race, even though the
                // next round would still do the same amount of damage.
                const auto impact = [&](Vec pos, double h, int elapsed) {
                    for (int k=elapsed; k<tank.reload; ++k) {
                        Vec push = (tower.pos-pos).unit();
                        if (distance(tower.pos,pos) < (mortar ? 4.45 : 1.85)) break;
                        const Vec step = drive_step(push,h,std::max(2.5,speed-.05625*k));
                        const Vec end = drive_position(pos,step);
                        if (enemy_blocks_path(tank,end) ||
                            !plan_tower_shot(end,mortar,false).impact) break;
                        pos = end;
                    }
                    const auto hit = plan_tower_shot(pos,mortar,false);
                    return hit.impact ? std::max(tower.shield,tank.reload+hit.impact-1) : 1000;
                };
                double h = tank.heading;
                Vec forward = drive_position(tank.pos,drive_step(drive,h,speed));
                if (impact(q,yaw,j) <= impact(forward,h,1)) return axis;
                break;
            }
            p = q;
        }
    }
    return drive;
}

}  // namespace zcy
