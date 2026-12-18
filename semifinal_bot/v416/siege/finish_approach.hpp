#pragma once

#include "../bot.hpp"

namespace zcy {

// Both allies are already in position. Keep the approach across locks
// while the other team's heavy moves around our home tower.
inline bool Bot::rejoin_siege_pair(const Tank& tank, Vec& bend) {
    const Tower& target = towers[1-side];
    if (tank.role!="assault" || tick<155 || target.locks>2 || tank.hp<=48 ||
        tank.burst || distance(tank.pos,target.pos)>24.5 ||
        distance(tank.pos,target.pos)<14. || incoming_mortar_targets(tank,8)) return false;
    int ready=0;
    for (const auto& partner : allies)
        if (partner.id!=tank.id && partner.hp>16 &&
            plan_tower_shot(partner.pos,partner.role=="heavy",false).impact) ++ready;
    if (ready!=2) return false;
    bool nearby_heavy=false;
    for (const auto& enemy : enemies) {
        if (distance(enemy.pos,tank.pos) < (enemy.role=="heavy" ? 1.15 : 2.4)) return false;
        if (enemy.role=="heavy" && distance(enemy.pos,towers[side].pos)<10. &&
            distance(enemy.pos,tank.pos)<7.) nearby_heavy=true;
    }
    if (target.locks<2 && !nearby_heavy && return_until<=tick) return false;
    if (return_until>tick && distance(tank.pos,return_bend)>.17 &&
        clear_path(tank.pos,return_bend) && !enemy_blocks_path(tank,return_bend)) {
        bend=return_bend;
        return true;
    }
    Vec next;
    if (!first_firing_bend(tank,next,true,true,1.5)) return false;
    bend=return_bend=next;
    return_until=tick+std::min(24,int(4*distance(tank.pos,bend))+5);
    return true;
}

// A returning assault or a scout released from interception may be
// close to the tower but several corners from a firing lane. Compare
// time to first damage, including travel, flight and the last shield.
inline bool Bot::finish_approach(const Tank& tank, Vec& waypoint, bool crossing) const {
    const Tower& tower = towers[1-side];
    const bool racing = tower.hp <= 110 && tank.hp > 48;
    // The last lock often arrives before the final fight is decided.
    // If the runner has lost its tower lane during the second lock,
    // restore a reachable line while the shield gives it time to move.
    const bool restore_lane = tank.role=="assault" && tower.locks==2 &&
        tick>=120 && tank.hp>24 && !tank.burst;
    const bool support = tank.role == "scout" && counterattack && racing;
    if ((!support && tank.role != "assault") ||
        (!crossing && !restore_lane && (tower.locks > 1 || tick < 160)) ||
        distance(tank.pos,tower.pos) > ((racing || restore_lane) ? 24 : 21) ||
        plan_tower_shot(tank.pos,false,false).impact)
        return false;
    // Do not leave a nearby, immediately usable opening or a close
    // interception just to shorten flight during the tower shield.
    if (support) {
        for (const Tank& e : enemies)
            if (distance(tank.pos,e.pos)<3.4 && clear_shot(tank.pos,e.pos)) return false;
        if (distance(tank.pos,waypoint) < 1.5 && clear_path(tank.pos,waypoint) &&
            plan_tower_shot(waypoint,false,true).impact) return false;
    }
    return first_firing_bend(tank,waypoint,racing||restore_lane,crossing||restore_lane);
}

inline bool Bot::first_firing_bend(const Tank& tank, Vec& waypoint, bool racing, bool crossing,
                                   double heavy_clearance, double* first_hit) const {
    if (first_hit) *first_hit = INF;
    const Tower& tower = towers[1-side];
    const int cols = width*2, rows = height*2;
    const auto center = [cols](int i) { return Vec{(i%cols)*.5,(i/cols)*.5}; };
    using Pair = std::pair<double,int>;
    std::priority_queue<Pair,std::vector<Pair>,std::greater<Pair>> open;
    std::vector<double> travel(cols*rows,INF);
    std::vector<int> parent(cols*rows,-1);
    const int x0 = int(std::round(2*tank.pos.x)), y0 = int(std::round(2*tank.pos.y));
    for (int y=std::max(0,y0-2); y<=std::min(rows-1,y0+2); ++y) {
        for (int x=std::max(0,x0-2); x<=std::min(cols-1,x0+2); ++x) {
            const int i = y*cols+x;
            const Vec p = center(i);
            if (!clear_path(tank.pos,p) || enemy_blocks_path(tank,p)) continue;
            travel[i] = distance(tank.pos,p);
            open.emplace(travel[i],i);
        }
    }
    double best = INF, damage_time = INF;
    int last = -1;
    while (!open.empty()) {
        const auto [cost,i] = open.top();
        open.pop();
        if (cost > travel[i]) continue;
        if (cost > (racing ? 17 : 14) || 4*cost > best) break;
        const Vec p = center(i);
        const auto hit = plan_tower_shot(p,false,true,int(std::ceil(4*cost)));
        if (hit.impact) {
            const double time = std::max({4*cost,double(tank.reload),1.}) + hit.impact-1;
            const double price = std::max(time,double(tower.shield)) + .2*time;
            if (price < best) {
                last=i;
                best=price;
                damage_time=std::max(time,double(tower.shield));
            }
            continue;
        }
        for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
            const int x=i%cols+dx, y=i/cols+dy;
            if (x<0 || y<0 || x>=cols || y>=rows || (!dx && !dy)) continue;
            const int j = y*cols+x;
            const double next = cost + (dx && dy ? .7071068 : .5);
            if (next >= travel[j] || !clear_path(p,center(j))) continue;
            // A scout can obstruct a later corner even if our first leg
            // is clear. Search the other side of it now, before leaving
            // the lane. Only commit to the visible part of the path.
            if ((racing || crossing) && next < 6.) {
                bool blocked = false;
                for (const auto& e : enemies) {
                    const Vec predicted = e.pos + e.velocity*std::min(4.,next*4.);
                    const double clearance = e.role=="heavy" ? heavy_clearance : .8;
                    if (segment_distance(p-e.pos,center(j)-e.pos)<clearance ||
                        segment_distance(p-predicted,center(j)-predicted)<clearance) blocked = true;
                }
                if (blocked) continue;
            }
            travel[j] = next;
            parent[j] = i;
            open.emplace(next,j);
        }
    }
    for (int i=last; i>=0; i=parent[i]) {
        const Vec goal = center(i);
        if (distance(tank.pos,goal)<.12 || !clear_path(tank.pos,goal) ||
            enemy_blocks_path(tank,goal)) continue;
        for (const Tank& ally : allies) {
            if (ally.id!=tank.id && distance(ally.pos,tank.pos)<2. &&
                segment_distance(tank.pos-ally.pos,goal-ally.pos)<.78) return false;
        }
        waypoint=goal;
        if (first_hit) *first_hit=damage_time;
        return true;
    }
    return false;
}

}  // namespace zcy
