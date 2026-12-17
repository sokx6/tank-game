#pragma once

#include "../bot.hpp"

namespace zcy {

// When all three enemy hulls commit to the middle, a scout already
// outside the wall should not keep reversing toward an unreachable
// mark. Find the first clear tower angle along its current outer lane.
inline bool Bot::scout_outer_shot(const Tank& scout, Vec& goal) {
    const Tower& target=towers[1-side];
    if (tick<35 || tick>125 || target.locks<3 || scout.hp<80 ||
        incoming_mortar_targets(scout,7)) return false;
    for (const Tank& enemy : enemies)
        if (distance(enemy.pos,scout.pos)<4.5) {
            scout_outer_until=-1;
            return false;
        }
    if (tick>scout_outer_until) {
        if (tick>70 || enemies.size()!=3 || std::abs(scout.pos.y-target.pos.y)<6. ||
            distance(scout.pos,target.pos)<16.) return false;
        for (const auto& enemy : enemies)
            if (std::abs(enemy.pos.y-target.pos.y)>2.5 ||
                std::abs(enemy.pos.x-target.pos.x)<6.) return false;
        // Sample only reachable straight runs. A bent route will need
        // ordinary path planning if a wall or a vehicle closes the slot.
        const double forward=target.pos.x>scout.pos.x ? 1. : -1.;
        double best=INF;
        for (double shift : {0.,.25,-.25,.5,-.5,1.,-1.}) {
            for (double run=4.;run<=15.;run+=.25) {
                const Vec place=scout.pos+Vec{run*forward,shift};
                if (distance(place,target.pos)>13.65 || !clear_path(scout.pos,place)) continue;
                auto shot=plan_tower_shot(place,false,false);
                if (!shot.impact || resource_blocks(place,shot.aim)) continue;
                const double due=4.*run+shot.impact+std::abs(shift);
                if (due<best) { best=due; scout_outer_goal=place; }
                break;
            }
        }
        if (best==INF) return false;
        scout_outer_until=tick+int(std::ceil(best))+5;
    }
    if (plan_tower_shot(scout.pos,false,true).impact) {
        scout_outer_goal=scout.pos;
    } else if (!clear_path(scout.pos,scout_outer_goal) ||
               distance(scout.pos,scout_outer_goal)<.08) {
        scout_outer_until=-1;
        return false;
    }
    scout_outer_tick=tick;
    goal=scout_outer_goal;
    return true;
}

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
