#pragma once

#include "../bot.hpp"

namespace zcy {

// Route the assault outside the central scrum on the two approaches where
// the old path made it follow the heavy or meet the opposing pair head-on.
inline bool Bot::opening_flank(const Tank& tank, Vec& goal) const {
    const bool garden = side == 1 && field_name == u8"青年园·月下回廊";
    const bool bridge = side == 0 && field_name == u8"云端·悬空平台";
    if (tank.role != "assault" || (!garden && !bridge) || tick > 111 || tank.hp <= 24 ||
        assault_started_siege || towers[1-side].locks != 3 ||
        plan_tower_shot(tank.pos,false,true).impact) return false;
    const auto stalled = stalled_ticks.find(tank.id);
    if (stalled != stalled_ticks.end() && stalled->second >= 4) return false;
    for (const auto& foe : enemies)
        if (distance(foe.pos,tank.pos) < 1.5) return false;
    // A delayed car rejoins a reachable leg without reversing to catch up.
    const auto follow = [&](const auto& points) {
        double nearest = INF;
        for (size_t i=1; i<std::size(points); ++i)
            nearest = std::min(nearest,segment_distance(points[i-1]-tank.pos,points[i]-tank.pos));
        if (nearest > 1.45) return false;
        const double sign = side == 1 ? -1. : 1.;
        for (int i=int(std::size(points))-1; i>0; --i) {
            const Vec p = points[i];
            if (sign*(p.x-tank.pos.x) < -.07 || distance(p,tank.pos) < .15 ||
                !clear_path(tank.pos,p) || enemy_blocks_path(tank,p)) continue;
            goal = p;
            return true;
        }
        return false;
    };
    if (garden) {
        // Take the grass outside the void, then turn into the narrow slot.
        constexpr Vec path[] = {
            {33.5,16.}, {27.48,17.48}, {25.48,19.50}, {22.85,19.50}, {20.35,18.65},
            {18.55,18.53}, {16.50,18.52}, {13.48,18.52}, {12.64,16.45}, {12.60,15.55}
        };
        return follow(path);
    }
    // Keep the lower bridge free for the heavy. Pass above the resource
    // point and leave space for a scout entering the bridge from below.
    constexpr Vec path[] = {
        {2.50,8.00}, {8.15,7.58}, {11.40,7.45}, {13.88,6.51}, {15.42,5.56},
        {17.80,5.50}, {19.65,5.55}, {21.52,5.60}
    };
    return follow(path);
}

// The regular opening driver also rewards proximity to the tower, which
// pulls the assault back into the central funnel before it clears the wall.
// Follow the actual bend on safe ticks and keep the driver's dodge otherwise.
inline Vec Bot::steer_flank(const Tank& tank, Vec goal, Vec drive, bool boost) const {
    if (!shots.empty() || incoming_mortar_targets(tank,8)) return drive;
    const Vec delta = goal-tank.pos;
    const double speed = next_move_speed(tank,boost);
    const Vec steer = delta.unit()*std::min(1.,10.*delta.length()/speed);
    double yaw = tank.heading;
    const Vec next = drive_position(tank.pos,drive_step(steer,yaw,speed));
    for (const auto* group : {&allies,&enemies})
        for (const Tank& other : *group)
            if (other.id != tank.id && segment_distance(tank.pos-other.pos,
                    next-other.pos-other.velocity) < .82) return drive;
    for (const Artillery& shell : artillery)
        if (shell.ticks <= 8 && distance(next,shell.pos) <= 2.5+.37*(shell.ticks-1)) return drive;
    return steer;
}

}  // namespace zcy
