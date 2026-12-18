#pragma once

#include "../bot.hpp"

namespace zcy {

// A late runner can cross the central bridge while both guns still
// hold the far shore. Don't make the northern detour past the shooter
// beside our tower. Break off if the crossing itself is contested.
inline Vec Bot::lake_join(const Tank& runner, Vec drive, bool boost) {
    if (side!=1 || field_name!=u8"东九·湖光" || tick<155 ||
        towers[0].locks>2 || runner.hp<=24) return drive;
    const Vec p=runner.pos;
    if (p.x<10.6 || p.y<6.7 || p.y>13.1) return drive;
    if (tick>lake_join_until) {
        if (p.x<28. || towers[0].hp>174. || runner.hp<=64 ||
            std::count_if(allies.begin(),allies.end(),[](const Tank& u){
                return u.role!="assault" && u.pos.x<16. && u.hp>0.;
            })!=2) return drive;
        lake_join_until=tick+108;
    }
    for (const auto& foe:enemies)
        if (foe.pos.x>14. && foe.pos.x<21. && foe.pos.y>10. &&
            foe.pos.y<14. && distance(p,foe.pos)<4.) return drive;
    constexpr Vec bends[]={{10.49,8.76},{14.53,9.48},{14.5,11.55},
                            {15.54,11.55},{20.92,11.7},{22.4,10.22},
                            {26.68,8.6},{28.45,8.5}};
    for (const Vec& goal:bends) {
        if (goal.x>p.x-.06 || !clear_path(p,goal)) continue;
        return safe_mortar_steer(runner,goal,drive,boost);
    }
    return drive;
}

// Two opposing runners can pass abreast in the narrow upper lane.
// Hold the southern edge instead of reversing into the wall at x=16.
inline Vec Bot::station_counterflow(const Tank& runner, Vec drive, bool boost) const {
    const Vec p=runner.pos;
    if (side!=0 || field_name!=u8"珞喻·雨夜车站" || tick>98 ||
        p.x<16. || p.x>20.35 || p.y<4.82 || p.y>6.3) return drive;
    for (const auto& foe:enemies)
        if (foe.role=="assault" && foe.pos.y<4.86 && foe.pos.x>p.x-1. &&
            foe.pos.x<p.x+6. && foe.velocity.x<-.06)
            return safe_mortar_steer(runner,{21.33,5.53},drive,boost);
    return drive;
}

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

// Clear the first bottleneck on the side that spawns behind it.
inline bool Bot::opening_flank(const Tank& tank, Vec& goal) const {
    const bool gate = side == 1 && field_name == u8"拓竹·双闸货站";
    const bool garden = field_name == u8"青年园·月下回廊";
    const bool bridge = field_name == u8"云端·悬空平台";
    const bool wire = field_name == u8"拓竹·线材料仓";
    const bool lake = field_name == u8"东九·湖光";
    const bool roof = field_name==u8"光谷·屋顶花园";
    const bool grove = field_name==u8"喻家山·梧桐道";
    const bool printer = field_name==u8"拓竹·打印工坊";
    if (tank.role != "assault" || (!gate && !garden && !bridge && !wire && !lake && !roof && !grove && !printer) || tick > 111 || tank.hp <= 24 ||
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
    if (printer) {
        // Use the same central-aisle assault route from either spawn.
        // Mirroring the tested red route gives blue a supported approach
        // instead of leaving its first bottleneck entirely to generic pathing.
        Vec path[]={{2.5,8.},{7.52,8.6},{11.48,9.47},{11.49,11.65},
            {11.5,14.48},{14.52,14.52},{15.56,16.45},{18.64,16.47},
            {20.41,15.95},{20.52,14.48},{24.38,14.54}};
        if (side==1) for (auto& q:path) q={width-q.x,height-q.y};
        return follow(path);
    }
    if (grove) {
        // Follow the safe edge behind the mortar, crossing beneath
        // the first wall and along the open side of the lower grove.
        Vec path[]={{2.5,8.0},{5.68,9.4},{7.62,10.25},{8.36,12.35},
            {8.49,14.54},{11.6,15.29},{14.46,15.66},{15.41,17.53},{18.8,18.72},
            {21.54,18.39},{22.35,17.23},{25.3,16.4},{27.68,16.52},
            {29.5,16.34},{30.65,15.23}};
        // Mirror the escort on blue. The far southern fork leaves the
        // runner fighting a shielded scout without a supporting gun.
        if (side==1) for (auto& q:path) q={width-q.x,height-q.y};
        return follow(path);
    }
    if (roof && side==0) {
        // Take the north lip of the gap alongside the scout.
        constexpr Vec path[] = {
            {2.5,8.},{4.8,7.78},{7.6,7.6},{9.28,5.95},
            {10.07,4.45},{14.55,4.54},{16.55,4.65},{17.6,5.5},
            {19.5,5.75},{21.85,5.82},{23.45,7.11},{23.5,7.66}
        };
        return follow(path);
    }
    if (roof && tick <= 75) {
        // Stay inside the southern rim while the scout crosses.
        Vec path[] = {
            {2.5,8.},{9.9,7.6},{12.9,7.02},{16.02,6.39},
            {17.02,6.1},{19.37,5.53},{21.6,5.45},{24.49,5.53}
        };
        for (Vec& q : path) q = {width - q.x, height - q.y};
        return follow(path);
    }
    if (bridge && tick <= 48) {
        // Cross the upper approach before the mortar reaches the lower choke.
        Vec path[] = {
            {2.5,8.0},{8.5,7.62},{10.3,8.50},{12.1,7.8},
            {15.1,7.2},{17.48,7.32},{19.42,6.27},{22.46,6.5},
            {25.3,6.42}
        };
        if (side == 1) for (Vec& q : path) q.x = width - q.x;
        return follow(path);
    }
    if (gate) {
        // Take the outer lane so the heavy can clear the central gate.
        Vec path[] = {
            {2.5,8.},{4.4,6.4},{6.6,5.3},{9.05,4.82},
            {14.55,3.91},{17.6,3.6},{20.14,3.8},{22.5,4.42},
            {24.48,4.44}
        };
        for (Vec& q : path) q.x = width - q.x;
        return follow(path);
    }
    if (garden && side == 0) {
        // Keep the runner north of the interception on the return bend.
        Vec path[] = {
            {2.5,8.},{9.8,8.38},{12.4,8.46},{14.47,8.43},
            {16.36,8.42},{20.5,8.52},{23.25,8.5}
        };
        return follow(path);
    }
    if (lake) {
        if (side==1) {
            // Cut inside the northern wall and trail the mortar
            // through the center. Leave the top pass to the scout.
            constexpr Vec middle[]={{33.5,8.},{31.47,8.53},{28.3,9.07},
                {25.46,9.22},{23.42,10.42},{21.47,11.62},{20.56,12.18},
                {17.55,12.52},{15.43,12.12},{12.42,11.42},{10.47,9.51},
                {9.51,9.44},{7.84,9.59}};
            return follow(middle);
        }
        // Approach on the spawn bank. Leave the centre bridge for the
        // mortar. At the narrow pass, take the far shoulder first if a
        // visible guard is moving onto the scout's line.
        const double sign=side==1 ? -1. : 1.;
        const double progress=side==1 ? width-tank.pos.x : tank.pos.x;
        for (const auto& enemy:enemies) {
            const double ahead=(enemy.pos.x-tank.pos.x)*sign;
            if (enemy.role!="scout" || ahead>11. || ahead< -1. ||
                enemy.pos.y>6.0 || enemy.pos.y<3.65 ||
                progress<12. || progress>20.3 ||
                tank.pos.y>5.2 || tick>85) continue;
            const Vec outside{side==1 ? 15.54 : width-15.54,2.90};
            if (clear_path(tank.pos,outside) && !enemy_blocks_path(tank,outside)) {
                goal=outside;
                return true;
            }
        }
        Vec path[] = {
            {33.5,8.}, {31.45,7.8}, {28.2,7.50}, {27.52,6.68},
            {27.48,5.52}, {26.8,4.74}, {24.4,4.23}, {22.2,4.02},
            {18.6,3.71}, {15.45,3.65}, {12.6,3.62}, {10.24,3.85},
            {8.23,4.61}, {7.82,5.9}, {7.8,7.54}, {7.83,8.86}
        };
        if (side==0) for (Vec& point:path) point.x=width-point.x;
        return follow(path);
    }
    if (wire) {
        if (side==1) {
            // Leave the northern screen to the scout. Loop behind the
            // home tower and trail the mortar outside the southern wall.
            constexpr Vec south[] = {
                {33.5,8.},{33.42,10.53},{32.55,12.8},{31.55,13.94},
                {29.54,15.54},{27.52,16.54},{22.46,17.5},{19.56,17.5},
                {17.59,17.49},{16.26,17.49},{15.53,19.46},{10.4,19.39},
                {8.5,18.54},{8.5,16.53}
            };
            return follow(south);
        }
        // Let navigation handle the spawn before joining the lower passage.
        if (tick < 28) return false;
        // Leave the upper interception to the scout.
        Vec path[] = {
            {2.5,8.},{2.58,10.53},{3.45,12.8},{4.45,13.94},
            {6.46,15.54},{8.48,16.54},{13.54,17.5},{16.44,17.5},
            {18.41,17.49},{19.74,17.49},{20.47,19.46},{25.6,19.39},
            {27.5,18.54},{27.5,16.53}
        };
        return follow(path);
    }
    if (garden) {
        // Cross behind the home tower and trail the heavy through the
        // upper gap. Cut through the grass, not the heavy's firing lane.
        constexpr Vec path[] = {
            {33.5,16.}, {32.20,13.75}, {31.95,11.15}, {31.65,10.42}, {30.1,9.96},
            {27.55,9.65}, {24.8,8.91}, {23.46,8.55}, {23.4,7.50}, {21.3,7.48},
            {20.46,7.45}, {20.3,6.45}, {18.,5.45}, {17.12,5.0}, {15.9,4.25},
            {13.15,3.8}, {11.55,3.3}
        };
        return follow(path);
    }
    return false;
}

// At the station's lower pass a scout coming down the inner edge
// can pin a runner against the left corner of the void. Move across
// the lane before contact. The outer edge leaves room for both hulls.
inline Vec Bot::lower_station_pass(const Tank& runner, Vec drive, bool boost) {
    if (side!=1 || field_name!=u8"珞喻·雨夜车站" || tick<43 || tick>87 ||
        runner.pos.x<14.7 || runner.pos.x>21.8 || runner.pos.y<16.8 ||
        runner.pos.y>19.76 || runner.hp<25) return drive;
    if (station_lower_until<tick) {
        if (runner.pos.x<18.7 || tick>57) return drive;
        bool inside=false;
        for (const auto& foe:enemies)
            if (foe.role=="scout" && foe.pos.x>12. && foe.pos.x<16.1 &&
                foe.pos.y>16. && foe.pos.y<18.55 && foe.velocity.x>.1 &&
                foe.velocity.y>-.01) inside=true;
        if (!inside) return drive;
        station_lower_until=tick+33;
    }
    if (incoming_mortar_targets(runner,5)) return drive;
    const Vec goal=runner.pos.y<19.22 && runner.pos.x>18.35 ?
        Vec{18.58,19.56} : Vec{14.46,19.54};
    if (!clear_path(runner.pos,goal)) return drive;
    const Vec cmd=(goal-runner.pos).unit();
    double yaw=runner.heading;
    const Vec next=runner.pos+drive_step(cmd,yaw,next_move_speed(runner,boost));
    if (!free_point(next,.383)) return drive;
    for (const Tank& foe:enemies)
        if (segment_distance(runner.pos-foe.pos,next-foe.pos-foe.velocity)<.77)
            return drive;
    for (const auto& shot:shots) {
        const Vec d=shot.pos-next;
        if (segment_distance(d,d+shot.dir*2.4)<.57) return drive;
    }
    return cmd;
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

inline Vec Bot::line_up_grass_burst(const Tank& tank, Vec direction, bool boost) const {
    // On the blue grass approach an enemy can cross the tower ray
    // just as the gun loads. Pick a nearby release point for the pair,
    // including the shot three ticks later. Don't override a real dodge.
    if (side==1 && tank.role=="assault" && field_name==u8"喻园·折线草廊" &&
        !tank.burst && tank.skill_ready && tank.reload<=5 &&
        tick<75 && towers[1-side].hp==300 && shots.empty() &&
        !incoming_mortar_targets(tank,6) && distance(tank.pos,towers[1-side].pos)<15.1) {
        const int wait=std::max(1,tank.reload);
        double best=INF;
        const Vec preferred=direction;
        for (int i=-2;i<16;++i) {
            const Vec cmd=i==-2 ? preferred : i==-1 ? Vec{} :
                Vec{std::cos(i*PI/8),std::sin(i*PI/8)};
            Vec p=tank.pos;
            double yaw=tank.heading;
            bool clear=true;
            for (int j=1;j<=wait;++j) {
                const Vec q=drive_position(p,drive_step(cmd,yaw,next_move_speed(tank,boost)));
                for (const auto* group : {&allies,&enemies}) {
                    for (const auto& other:*group)
                        if (other.id!=tank.id && segment_distance(p-other.pos-other.velocity*(j-1),
                                q-other.pos-other.velocity*j)<1.) clear=false;
                }
                p=q;
            }
            if (!clear) continue;
            const TowerShot first=plan_tower_shot(p,false,true,wait);
            if (!first.impact || !plan_tower_shot(p,false,true,wait+3).impact) continue;
            const Vec aim=first.aim-p;
            if (std::abs(angle_difference(std::atan2(aim.y,aim.x),tank.turret))>wait*PI/5) continue;
            const double score=first.impact+.2*distance(preferred,cmd);
            if (score<best) { best=score; direction=cmd; }
        }
    }
    return direction;
}

}  // namespace zcy
