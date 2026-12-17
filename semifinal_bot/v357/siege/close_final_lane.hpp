#pragma once

#include "../bot.hpp"

namespace zcy {

// Without a heavy, four assault hits and two scout hits can be needed.
// Maximise the first flight while preserving the release on shield expiry.
// The burst and two reloads then have 33 ticks to close the distance.
inline bool Bot::stage_last_burst(const Tank& tank, Vec& drive) {
    const Tower& tower = towers[1-side];
    if (tower.locks || !tower.shield || !tank.skill_ready || tank.hp <= 32 ||
        tank.burst || !shots.empty() || incoming_mortar_targets(tank,6)) return false;
    for (const Tank& foe : enemies)
        if (distance(foe.pos,tank.pos) < 7.) return false;
    for (const Tank& ally : allies)
        if (ally.role=="heavy" && distance(ally.pos,tower.pos)<14.) return false;
    const Vec axis = (tank.pos-tower.pos).unit();
    if (launch_tick <= tick) {
        const auto current = plan_tower_shot(tank.pos,false,true);
        if (!current.impact || tower.shield < 14 || tank.speed > 2.51) return false;
        for (int flight=10;flight>current.impact+1;--flight) {
            const int left = tower.shield-flight+1;
            if (left < tank.reload) continue;
            const Vec p = tower.pos+axis*(1.85+1.2*(flight-1)-.66);
            if (distance(p,tank.pos)*4+6 > left || !clear_path(tank.pos,p) ||
                !clear_path(p,p-axis*4.5) || enemy_blocks_path(tank,p)) continue;
            if (plan_tower_shot(p,false,true,left,&tank,flight).impact != flight ||
                !plan_tower_shot(p-axis*.75,false,true,left+3).impact ||
                !plan_tower_shot(p-axis*4.5,false,true,left+18).impact) continue;
            launch_tick = tick+left;
            burst_station = p;
            break;
        }
    }
    const int remaining = launch_tick-tick;
    if (remaining <= 0 || tower.shield-remaining >= 10 || tank.reload > remaining) return false;
    const Vec delta = burst_station-tank.pos;
    if (delta.length() > .25*remaining+.005 || !clear_path(tank.pos,burst_station)) return false;
    for (const Tank& ally : allies)
        if (ally.id != tank.id && segment_distance(tank.pos-ally.pos,burst_station-ally.pos)<.82)
            return false;
    drive = delta.length() > .002 ? delta.unit()*std::min(1.,4.*delta.length()) : axis*(-.0001);
    return true;
}

// Once the last shield has been fired through, the first hit is committed.
// Use the reload to round a corner even if the middle of the move briefly
// loses sight of the tower. The next shot must have a clear launch point.
inline Vec Bot::close_final_lane(const Tank& tank, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    if (tower.locks || tank.burst || tank.reload < 1 || tank.reload > 15 ||
        tower.shield >= tank.reload || !shots.empty() || incoming_mortar_targets(tank,6)) return drive;
    for (const Tank& foe : enemies)
        if (distance(foe.pos,tank.pos)<6.) return drive;
    if (reload_run.release == tick+tank.reload &&
        distance(reload_run.from[tank.reload],tank.pos)<.04) {
        const Vec command = reload_run.command[tank.reload];
        double yaw = tank.heading;
        const Vec p = drive_position(tank.pos,drive_step(command,yaw,next_move_speed(tank,boost)));
        for (const Tank& ally : allies)
            if (ally.id != tank.id &&
                segment_distance(tank.pos-ally.pos,p-ally.pos-ally.velocity)<.78) return drive;
        if (tank.reload>1 || plan_tower_shot(p,false,true).impact) return command;
        return drive;
    }
    if (tank.reload < 4 || distance(tank.pos,tower.pos)<4.) return drive;
    const TowerShot now = plan_tower_shot(tank.pos,false,true);
    if (!now.impact) return drive;
    const double speed = next_move_speed(tank,boost);
    const Vec forward = (tower.pos-tank.pos).unit();
    const Vec across{-forward.y,forward.x};
    double best = now.impact;
    Vec choice = drive;
    for (double angle : {0.,.38,-.38,.32,-.32,.67,-.67,1.05,-1.05,1.45,-1.45}) {
        const Vec entry = forward*std::cos(angle)+across*std::sin(angle);
        for (int turn : {2,4,6,9}) for (double bend : {0.,-.08,.08,-.16,.16}) {
            ReloadRun plan;
            plan.release = tick+tank.reload;
            Vec p = tank.pos;
            double h = tank.heading;
            bool clear = true;
            for (int i=0; i<tank.reload; ++i) {
                Vec cmd = entry;
                if (i>=turn) {
                    const Vec axis = (tower.pos-p).unit();
                    cmd = axis*std::cos(bend) + Vec{-axis.y,axis.x}*std::sin(bend);
                }
                plan.from[tank.reload-i] = p;
                plan.command[tank.reload-i] = cmd;
                const Vec next = drive_position(p,drive_step(cmd,h,std::max(2.5,speed-.05625*i)));
                for (const Tank& ally : allies) {
                    if (ally.id == tank.id) continue;
                    const Vec v = ally.velocity;
                    if (segment_distance(p-ally.pos-v*std::min(4,i),
                                         next-ally.pos-v*std::min(4,i+1)) < .81) clear = false;
                }
                if (!clear) break;
                p = next;
            }
            if (!clear) continue;
            const auto next = plan_tower_shot(p,false,true,tank.reload);
            if (!next.impact || next.impact >= now.impact) continue;
            const auto before = plan_tower_shot(plan.from[2],false,true,tank.reload-1);
            if (!before.impact) continue;
            const double cost = next.impact + .035*distance(p,tower.pos) + .002*std::abs(angle);
            if (cost < best) { best = cost; choice = entry; reload_run = plan; }
        }
    }
    return choice;
}

}  // namespace zcy
