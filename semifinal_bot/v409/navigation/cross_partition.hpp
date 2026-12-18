#pragma once

#include "../bot.hpp"

namespace zcy {

// When both enemy attackers take the far lane, following their projected
// position can leave the scout running along the wrong side of a long wall.
// Cross the passage first while the other team's runner is still upstream.
inline ScoutCover Bot::cross_partition(const Tank& scout) {
    if (tick < 40 || tick > 105 || scout.hp < 72 || towers[1-side].locks < 3 ||
        plan_tower_shot(scout.pos,false,true).impact || incoming_mortar_targets(scout,6))
        return {};
    const Tank *runner = nullptr, *heavy = nullptr;
    for (const auto& enemy : enemies) {
        if (enemy.role == "assault") runner = &enemy;
        if (enemy.role == "heavy") heavy = &enemy;
        if (enemy.role == "scout" && distance(scout.pos,enemy.pos) < 2.5) return {};
    }
    if (!runner || runner->shielded || distance(scout.pos,runner->pos) < 1.2) return {};
    const Vec home = towers[side].pos;
    const Vec center = (home+towers[1-side].pos)*.5;
    const Vec inward = (home-center).unit();
    const bool tracking = tick < partition_end && tick-partition_tick <= 12;
    if (!tracking) {
        // A heavy more than a few strides in front usually takes the
        // outer lane. Leave that staggered column to the normal driver.
        if (!heavy || partition_end >= 0 || tick > 62 ||
            dot(heavy->pos-runner->pos,inward) > 2. ||
            std::abs(runner->pos.y-scout.pos.y)<3.5 ||
            std::abs(heavy->pos.y-runner->pos.y)>3.95 ||
            dot(runner->pos-center,inward)>-.4 ||
            dot(heavy->pos-center,inward)>1. ||
            dot(scout.pos-center,inward)<0. ||
            dot(scout.pos-center,inward)>7. ||
            std::abs(heavy->pos.y-center.y)<1.6 ||
            (scout.pos.y-center.y)*(heavy->pos.y-center.y)>0.) return {};
        // Find a continuous passage flanked by obstacles. The two ends
        // must fit the scout without cutting the corner on its first turn.
        bool found = false;
        for (double d = 4.5; d <= 9.; d += .5) {
            const Vec entry{center.x+d*inward.x,scout.pos.y};
            const Vec exit{entry.x, center.y + (heavy->pos.y > center.y ? 2. : -2.)};
            const Vec mouth{entry.x,center.y};
            if (!free_point(mouth) || free_point(mouth+inward*.8) || free_point(mouth-inward*.8) ||
                !clear_path(scout.pos,entry) || !clear_path(entry,exit) ||
                !clear_path(exit,exit-inward*1.5) ||
                !clear_shot(exit,exit-inward*3.5)) continue;
            partition_entry = entry;
            partition_exit = exit;
            partition_end = tick + int(4*distance(scout.pos,entry)+4*distance(entry,exit))+16;
            partition_inside = false;
            found = true;
            break;
        }
        if (!found) return {};
    }
    if (dot(runner->pos-scout.pos,inward)>1.5) return {};
    if (std::abs(scout.pos.x-partition_entry.x)<.12 &&
        clear_path(scout.pos,partition_exit)) partition_inside = true;
    Vec waypoint = partition_inside ? partition_exit : partition_entry;
    if (partition_inside && std::abs(scout.pos.y-partition_exit.y)<.4) {
        const Vec meet = runner->pos + (home-runner->pos).unit()*.8;
        if (clear_path(scout.pos,meet)) waypoint=meet;
    }
    if (!clear_path(scout.pos,waypoint)) {
        // Recenter after a turn or a dodge before resuming the crossing.
        waypoint = {partition_exit.x,scout.pos.y};
        if (!clear_path(scout.pos,waypoint)) return {};
    }
    const Vec step = (waypoint-scout.pos).unit()*.25;
    for (const auto& shot : shots) {
        const Vec delta = shot.pos-scout.pos;
        if (!scout.shielded && segment_distance(delta,delta+shot.dir*3.6-step)<.75) return {};
    }
    partition_tick = pin_tick = tick;
    return {runner,waypoint};
}

}  // namespace zcy
