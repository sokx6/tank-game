#pragma once

#include "../bot.hpp"

namespace zcy {

// When a resource covers the exit from a crossing, a runner going
// homeward can draw the scout off the only clear angle to the tower.
// Set up beside the resource, keeping room to pass the other vehicle.
inline bool Bot::open_station_lane(const Tank& scout, const Tank* runner, Vec& lane) {
    const auto& tower=towers[1-side];
    const bool holding = tick<=rim_until && tick-rim_tick<=2;
    const bool last_shield = !tower.locks && tower.shield &&
        (holding || tower.shield>=16);
    if ((tower.locks!=1 && !last_shield) ||
        active_resources.empty() || scout.hp<=48 ||
        (runner && distance(runner->pos,tower.pos)<16.) ||
        incoming_mortar_targets(scout,6)) return false;
    bool supported=false;
    for (const auto& ally : allies)
        if (ally.role=="heavy" && ally.hp>16 && plan_tower_shot(ally.pos,true,false).impact)
            supported=true;
    if (!supported) return false;
    const Tank* enemy=nullptr;
    for (const auto& foe : enemies) {
        if (distance(foe.pos,scout.pos)<3. && (foe.role!="assault" || foe.hp<=32))
            return false;
        if (foe.role=="assault") enemy=&foe;
    }
    if (!scout.shielded) {
        for (const Shot& shot : shots) {
            Vec start=shot.pos-scout.pos;
            if (segment_distance(start,start+shot.dir*4.8)<1.1) return false;
        }
        if (enemy && distance(enemy->pos,scout.pos)<1.8) return false;
    }
    if (!holding) {
        if (!enemy || enemy->hp<=48 || distance(enemy->pos,scout.pos)>8. ||
            dot(enemy->velocity,(towers[side].pos-enemy->pos).unit())<.12 ||
            (!last_shield && plan_tower_shot(scout.pos,false,false).impact)) return false;
        double best=INF;
        for (const Vec center : active_resources) {
            if (distance(center,scout.pos)>2.2 || distance(center,tower.pos)>13.) continue;
            for (int i=0;i<24;++i) {
                const Vec d{std::cos(i*PI/12),std::sin(i*PI/12)};
                const Vec p=center+d*1.08;
                const double travel=distance(scout.pos,p);
                if (travel>2.5 || !clear_path(scout.pos,p) || enemy_blocks_path(scout,p)) continue;
                const int reach=std::max(1,int(std::ceil(4.*travel)));
                const auto shot=plan_tower_shot(p,false,true,std::max(reach,scout.reload));
                if (!shot.impact) continue;
                const Vec offset=enemy->pos-p;
                const double space=segment_distance(offset,offset+enemy->velocity*22.);
                if (space<.9) continue;
                const double cost=std::max(reach,scout.reload)+shot.impact-std::min(2.,space);
                if (cost<best) { best=cost; rim_position=p; }
            }
        }
        if (best==INF) return false;
        rim_until=tick+42;
    }
    if (!clear_path(scout.pos,rim_position) || enemy_blocks_path(scout,rim_position) ||
        !plan_tower_shot(rim_position,false,false).impact) return false;
    rim_tick=tick;
    lane=rim_position;
    return true;
}

}  // namespace zcy
