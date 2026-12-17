#pragma once

#include "../bot.hpp"

namespace zcy {

// The pulse sometimes puts a heavy and scout exactly one hull apart.
// A straight run towards the tower then keeps both in contact. Spend
// the first part of the reload separating along the wall, keeping the
// next shot clear, before converging on the tower.
inline bool Bot::clear_partner(const Tank& scout, Vec& command) const {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.shield >= scout.reload || scout.reload < 5 ||
        !shots.empty() || incoming_mortar_targets(scout,5) ||
        distance(scout.pos,tower.pos) < 3.05) return false;
    for (const Tank& foe : enemies)
        if (distance(scout.pos,foe.pos)<6.) return false;
    const Tank* partner = nullptr;
    for (const Tank& ally : allies)
        if (ally.role=="heavy" && distance(ally.pos,scout.pos) < 1.) partner = &ally;
    if (!partner) return false;
    const Vec toward = (tower.pos-scout.pos).unit();
    const Vec away = (scout.pos-partner->pos).unit();
    if (dot(away,toward) > .36 || !plan_tower_shot(scout.pos,false,true).impact) return false;
    for (double skew : {.75,1.,1.35,2.,3.}) {
        const Vec dir = (toward+away*skew).unit();
        double h = scout.heading;
        const Vec p = drive_position(scout.pos,drive_step(dir,h,next_move_speed(scout,false)));
        if (distance(p,partner->pos)<distance(scout.pos,partner->pos)+.04 ||
            distance(p,tower.pos)>=distance(scout.pos,tower.pos)
            || !plan_tower_shot(p,false,true).impact) continue;
        command = dir;
        return true;
    }
    return false;
}

// A full heavy blast, one assault burst and a scout hit add up to 74.
// During the last shield, schedule the scout's *second* impact as well.
// For a straight 15-tick sprint we can shorten the flight by five ticks
// if the first shot enters near the edge and the next one goes straight.
inline bool Bot::final_pair(const Tank& scout, Vec& command, bool& boost) {
    const Tower& tower = towers[1-side];
    const auto cancel = [&]() { pair_release = -1; return false; };
    if (pair_locks != tower.locks) {
        pair_locks = tower.locks;
        pair_release = -1;
    }
    if (tower.locks > 1 || scout.hp <= 16 || (tick > pair_release+15 && !tower.shield) ||
        incoming_mortar_targets(scout,7)) return cancel();
    // The same 74-point combination can strand the penultimate phase.
    // Stage two scout shots while the assault keeps its burst for the end.
    if (tower.locks && pair_release < 0) {
        if (tower.shield < 15 || distance(scout.pos,tower.pos)>9.) return false;
        bool assault = false, heavy = false;
        for (const auto& ally : allies) {
            if (ally.id == scout.id || !ally.reload_known) continue;
            const bool mortar = ally.role == "heavy";
            const auto plan = plan_tower_shot(ally.pos,mortar,true);
            if (!plan.impact || ally.reload+plan.impact-1 > tower.shield+2) continue;
            if (mortar && distance(ally.pos,tower.pos)<=9.5) heavy = true;
            if (!mortar && ally.skill_ready) assault = true;
        }
        if (!heavy || !assault) return false;
    }
    for (const auto& shot : shots) {
        Vec p = shot.pos-scout.pos;
        if (segment_distance(p,p+shot.dir*6.) < 2.) return cancel();
    }
    for (const auto& foe : enemies) {
        const double range = tower.locks && foe.role == "scout" ? 4. : 6.;
        if (distance(scout.pos,foe.pos) < range && clear_shot(scout.pos,foe.pos)) return cancel();
    }

    if (pair_release < 0) {
        if (tower.shield < 15 || tower.shield > 30 || scout.speed > 2.51 ||
            !plan_tower_shot(scout.pos,false,true).impact) return false;
        const Vec ray = (scout.pos-tower.pos).unit();
        const Vec normal{-ray.y,ray.x};
        double best = INF;
        for (int gain : {5,4,3}) for (int flight : {10,9,8,7,6,5,4}) {
            if (tower.locks ? gain==5 : gain==3) continue;
            if (flight <= gain) continue;
            const int wait = tower.shield - flight + 1;
            if (scout.reload > wait) continue;
            const double radius = gain == 5 ? 1.85 + (flight-5)*1.2 + 3.75 - .02 :
                1.85 + (flight-1)*1.2 + .06;
            // At a wall the pulse can leave us next to the tower. Look along
            // the wall for an oblique first shot, then reverse towards the tower.
            const bool close = distance(scout.pos,tower.pos) < 5.;
            for (double shift : {0.,.045,-.045,.09,-.09,.16,-.16,.24,-.24,.32,-.32,
                                 .44,-.44,.56,-.56,.68,-.68,.8,-.8,.88,-.88,.94,-.94,
                                 1.,-1.,1.08,-1.08,1.16,-1.16,1.24,-1.24,1.32,-1.32}) {
                if (std::abs(shift) > .32 && !close) continue;
                const Vec axis = ray*std::cos(shift)+normal*std::sin(shift);
                const Vec station = tower.pos + axis*radius;
                const Vec follow = station - axis*3.75;
                const double travel = distance(scout.pos,station);
                if (travel*4 > wait || !clear_path(scout.pos,station) ||
                    !clear_path(station,follow) || enemy_blocks_path(scout,station)) continue;
                if (travel*4 + 6 > wait) {
                    if (!close) continue;
                    // Simulate the turn, slide along walls and allow time to
                    // face the tower before the reload run. No boost assumed.
                    double heading = scout.heading;
                    Vec p = scout.pos;
                    for (int step=0; step<wait; ++step) {
                        Vec d = station-p;
                        Vec drive = d.length() > .002 ? d.unit()*std::min(1.,4.*d.length()) :
                            (tower.pos-p).unit()*.0001;
                        p = drive_position(p, drive_step(drive,heading,2.5));
                    }
                    if (distance(p,station) > .002 ||
                        std::abs(dot(axis,Vec{std::cos(heading),std::sin(heading)})) < .96) continue;
                }
                const auto first = plan_tower_shot(station,false,true,wait,&scout,flight);
                const auto next = plan_tower_shot(follow,false,true,wait+15);
                if (first.impact != flight || next.impact != flight-gain) continue;
                // A collected resource may return during this shield.
                bool occupied = false;
                for (const auto& point : resource_points)
                    if (segment_distance(station-point,first.aim-point) < .78 ||
                        segment_distance(follow-point,next.aim-point) < .78) occupied = true;
                for (const auto& ally : allies) {
                    if (ally.id == scout.id) continue;
                    if (segment_distance(station-ally.pos,follow-ally.pos)<.88 ||
                        segment_distance(scout.pos-ally.pos,station-ally.pos)<.88) occupied=true;
                }
                if (occupied) continue;
                const double cost = (5-gain)*10. + travel + std::abs(shift)*3.;
                if (cost >= best) continue;
                best = cost;
                pair_station = station;
                pair_release = tick + wait;
            }
        }
        if (best == INF) return false;
    }
    const Vec inward = (tower.pos-scout.pos).unit();
    const int left = pair_release - tick;
    if (left > 0 && !plan_tower_shot(pair_station,false,true,left).impact) return cancel();
    if (left <= 0) {
        if (scout.reload == 0 || left <= -15 || !clear_path(scout.pos,scout.pos+inward*.25))
            return cancel();
        command = inward;
    } else {
        const Vec delta = pair_station-scout.pos;
        if (delta.length() > .25*left+.01 || !clear_path(scout.pos,pair_station)) return cancel();
        if (delta.length() > .002) command = delta.unit()*std::min(1.,4.*delta.length());
        else command = inward*.0001;  // align the hull before starting the reload sprint
    }
    boost = left <= 0 && scout.boost_cooldown <= 1;
    return true;
}

}  // namespace zcy
