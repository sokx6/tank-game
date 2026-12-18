#pragma once

#include "../bot.hpp"

namespace zcy {

// A southern column can cut off both attackers. The northern scout
// has a shorter route to the tower than back across the void to them.
inline bool Bot::take_open_bridge(const Tank& scout, Vec& lane) {
    const Vec p=scout.pos;
    if (side==1 && field_name==u8"东九·湖光" && tick>=38 && tick<170 &&
        scout.hp>32 && p.y<8. && p.x>7. && !incoming_mortar_targets(scout,6)) {
        // Both attackers can be bottled up on the centre bridge. Finish
        // the northern crossing while they keep the opposing runner busy.
        if (tick>open_bridge_until && p.x>20. && p.x<26. && tick<86 &&
            std::any_of(enemies.begin(),enemies.end(),[](const Tank& e) {
                return e.role=="assault" && e.pos.y>10. && e.pos.y<14. && e.pos.x<20.;
            })) open_bridge_until=tick+95;
        if (tick<=open_bridge_until) {
            if (plan_tower_shot(p,false,true).impact) {
                lane=p;
                return true;
            }
            for (const Vec q:{Vec{7.75,9.48},Vec{7.85,4.48},Vec{12.5,3.81},
                              Vec{17.6,3.62},Vec{20.42,4.32}}) {
                if (q.x>=p.x-.05 || !clear_path(p,q) || enemy_blocks_path(scout,q)) continue;
                support_step=tick;
                lane=support_bend=q;
                return true;
            }
        }
    }
    if (side!=0 || field_name!=u8"云端·悬空平台" || tick<50 || p.x<16. ||
        p.y>10.7 || scout.hp<=48 || towers[1].locks==0 ||
        incoming_mortar_targets(scout,6)) return false;
    if (std::any_of(enemies.begin(),enemies.end(),[&](const Tank& foe) {
        return distance(p,foe.pos)<4.5;
    })) {
        open_bridge_until=-1;
        return false;
    }
    if (tick>open_bridge_until) {
        if (tick>112 || towers[1].locks<3 ||
            std::count_if(enemies.begin(),enemies.end(),[](const Tank& e) {
                return e.pos.y>14. && e.pos.x<24.;
            })<2) return false;
        open_bridge_until=tick+104;
    }
    if (plan_tower_shot(p,false,true).impact) {
        lane=p;
        return true;
    }
    for (const Vec q:{Vec{27.93,9.62},Vec{24.4,7.54},Vec{23.32,7.52},Vec{20.43,7.48}}) {
        if (q.x<=p.x+.05 || !clear_path(p,q) || enemy_blocks_path(scout,q)) continue;
        support_step=tick;
        lane=support_bend=q;
        return true;
    }
    return false;
}

// When the runner and its marker block the same ray, clear the
// upper corner instead of queuing behind the runner for a duel.
inline bool Bot::moon_outer_shot(const Tank& scout, const Tank* runner, Vec& lane) {
    if (side!=1 || field_name!=u8"青年园·月下回廊" || towers[0].locks!=3 ||
        scout.pos.y>5.7 || scout.pos.x>15.8 || scout.pos.x<7. ||
        scout.hp<48 || incoming_mortar_targets(scout,6)) return false;
    if (tick>moon_outer_until) {
        if (!runner || runner->pos.x<8. || runner->pos.x>11.8 || runner->pos.y>5. ||
            towers[0].hp>241. || std::any_of(allies.begin(),allies.end(),[](const Tank& u){
                return u.role=="heavy" && u.pos.x<17.;
            })) return false;
        bool marked=false;
        for (const auto& e:enemies)
            if (e.role=="scout" && distance(e.pos,runner->pos)<2.7) marked=true;
        if (!marked) return false;
        moon_outer_until=tick+39;
    }
    if (plan_tower_shot(scout.pos,false,true).impact) {
        lane=scout.pos;
    } else {
        lane=scout.pos.x>9.4 ? Vec{8.74,2.97} : Vec{8.62,6.85};
        if (!clear_path(scout.pos,lane)) return false;
    }
    return true;
}

// Screen the first direct volley while the mortar crosses underneath.
// In the lower grass the runner can fire twice without being seen.
// Project its last line through the near exit and cover that line only
// while shielded. Do not turn into the friendly mortar's path.
inline bool Bot::screen_grass_burst(const Tank& scout, Vec& point, ScoutCover& chase) {
    if (side==1 && field_name==u8"喻园·折线草廊" && tick>=37 && tick<=62 &&
        (scout.skill_ready || scout.shielded) && towers[side].hp>=300 &&
        !incoming_mortar_targets(scout,6)) {
        // The volley is usually already in flight when the attacker
        // reappears. Cover its diagonal to our tower from the near side.
        const Tank* runner=nullptr;
        for (const auto& foe:enemies) {
            if (foe.role!="assault" || foe.pos.y<7.7 || foe.pos.y>=9.2 ||
                foe.pos.x<=12. || foe.pos.x>=18. || foe.velocity.x<=.13) continue;
            // A late crossing is covered by our usual route. Only split
            // the pair if the runner can reach the firing lane by reload.
            if (tick-screen_grass_seen>3 && (tick>50 ||
                foe.pos.x+(55-tick)*foe.velocity.x<17.)) continue;
            screen_grass_seen=tick;
            runner=&foe;
        }
        if (tick-screen_grass_seen<=17) {
            const Vec edge{22.24,9.57};
            if (clear_path(scout.pos,edge)) {
                screen_grass_step=tick;
                point=screen_grass_point=edge;
                if (runner) chase={runner,point};
                return true;
            }
        }
    }
    if (side!=0 || field_name!=u8"喻园·折线草廊" || tick<44 || tick>61 ||
        (!scout.shielded && !scout.skill_ready) || towers[side].hp<300 || scout.pos.y>15.4 ||
        incoming_mortar_targets(scout,6)) return false;
    const Tank* runner=nullptr;
    for (const auto& foe:enemies) {
        if (foe.role!="assault") continue;
        if (foe.pos.y<14.8 || foe.pos.y>16.45 || foe.pos.x<17.7 ||
            foe.pos.x>22. || foe.velocity.x>.06) {
            screen_grass_seen=-100;
            return false;
        }
        if (tick-screen_grass_seen>3 && (foe.velocity.x>-.17 ||
            std::abs(foe.velocity.y)>.045 || foe.pos.y>15.8 || foe.pos.x<19.6 ||
            std::abs(angle_difference(foe.turret,std::atan2(12.-foe.pos.y,6.-foe.pos.x)))>.065))
            return false;
        runner=&foe;
        screen_grass_seen=tick;
    }
    if (tick-screen_grass_seen>13) return false;
    const Vec aim{13.35,14.48};
    if (!clear_path(scout.pos,aim)) return false;
    for (const Tank& ally:allies) {
        if (ally.id==scout.id) continue;
        const Vec step=(aim-scout.pos).unit()*.25;
        const Vec now=scout.pos-ally.pos;
        if (segment_distance(now,now+(step-ally.velocity)*4.)<.83) return false;
    }
    screen_grass_step=tick;
    point=screen_grass_point=aim;
    if (runner) chase={runner,point};
    return true;
}

// A lock at the far tower must not cancel a nearly complete interception.
// Compare the last direct hit to an optimistic trip to our firing line.
inline ScoutCover Bot::finish_home_mortar(const Tank& scout) {
    const Tower& goal=towers[1-side];
    const Tower& home=towers[side];
    if (goal.locks!=1 || home.locks<1 || scout.hp<=48 || allies.size()<2 ||
        incoming_mortar_targets(scout,6)) return {};
    const Tank* gun=nullptr;
    for (const Tank& foe:enemies) {
        if (foe.role=="heavy") gun=&foe;
        if (foe.role=="assault" && distance(foe.pos,scout.pos)<4.) return {};
    }
    if (!gun || gun->hp>48 || gun->shielded || distance(home.pos,gun->pos)>8. ||
        !clear_shot(scout.pos,gun->pos) || resource_blocks(scout.pos,gun->pos,.03) ||
        !clear_path(scout.pos,gun->pos)) return {};
    const bool holding=tick<=finish_mortar_until && tick-finish_mortar_seen<=3;
    const double gap=distance(scout.pos,gun->pos);
    if (gap>(holding ? 3.4 : 1.65)) return {};
    if (!holding) {
        const int hits=int(std::ceil(gun->hp/16.));
        const int delay=std::max(1,scout.reload)+(hits-1)*15;
        const double fastest=std::max(0.,distance(scout.pos,goal.pos)-13.85)/.3625+10.;
        // Trading one 10-point direct shot for a denied full mortar
        // impact still leaves the other two attackers ahead in the race.
        if (tick-finish_mortar_seen<45 || goal.shield<18 || delay>fastest+15. ||
            (gun->reload_known && delay>=gun->reload+35)) return {};
        finish_mortar_until=tick+delay+5;
    }
    finish_mortar_seen=tick;
    if (shots.empty() || scout.shielded) pin_tick=tick;
    return {gun,gun->pos};
}

// When both siege vehicles take the lake bridge, commit to the alley
// between the two walls. Turning back to escort the upper runner halfway
// through the alley leaves both enemy guns free at the bridge exit.
inline bool Bot::cover_bridge(const Tank& scout, Vec& point, ScoutCover& chase) {
    if (side!=0 || field_name!=u8"东九·湖光" || tick<40 || tick>102 ||
        scout.hp<=48 || scout.pos.x<9.9 || scout.pos.x>13.75 ||
        scout.pos.y>10.5 || incoming_mortar_targets(scout,6)) return false;
    const Tank *runner=nullptr, *gun=nullptr;
    for (const auto& foe:enemies) {
        if (foe.role=="assault") runner=&foe;
        if (foe.role=="heavy") gun=&foe;
    }
    const auto entering=[](const Tank* foe) {
        return foe && foe->pos.x>=14. && foe->pos.x<=21.5 &&
            foe->pos.y>=10.8 && foe->pos.y<=13.4;
    };
    if (entering(runner) && entering(gun) && tick<70 &&
        scout.pos.x<11.9 && scout.pos.y<7.) bridge_seen=tick;
    if (tick-bridge_seen>36 || (runner && runner->pos.y<8.)) return false;
    if (scout.pos.y>8.4 && runner && runner->pos.x<16.5 &&
        clear_shot(scout.pos,runner->pos)) return false;
    constexpr Vec route[]={{13.91,10.64},{13.48,9.54},{10.55,8.64},
                           {10.49,7.36},{10.48,4.51}};
    for (const Vec p:route) {
        if (p.y<scout.pos.y-.1 || distance(scout.pos,p)<.14 ||
            !clear_path(scout.pos,p)) continue;
        bridge_step=tick;
        point=bridge_turn=p;
        if (runner) chase={runner,p};
        else if (gun) chase={gun,p};
        return true;
    }
    return false;
}

// Hold the inner shoulder before the mortar can park at the supply
// point. The runner in the outer grass repeatedly appears and vanishes.
inline ScoutCover Bot::block_bend(const Tank& scout) {
    if (side!=1 || field_name!=u8"喻园·折线草廊" || tick<49 || tick>174 ||
        allies.size()<2 || scout.hp<=48 || scout.pos.y<9. || scout.pos.y>11. ||
        towers[0].locks<1 || incoming_mortar_targets(scout,6)) return {};
    const Tank* gun=nullptr;
    for (const auto& foe:enemies) {
        if (foe.role=="heavy") gun=&foe;
        if (foe.role=="assault" && foe.hp<=16 && distance(foe.pos,scout.pos)<2.3 &&
            clear_shot(scout.pos,foe.pos)) return {};
    }
    if (!gun || gun->shielded || gun->pos.y<9.75 || gun->pos.y>10.8 ||
        gun->pos.x>19.85 || gun->pos.x>scout.pos.x+.05 ||
        !clear_path(scout.pos,gun->pos)) return {};
    const bool holding=tick-bend_seen<=3;
    const double gap=distance(scout.pos,gun->pos);
    if (holding) {
        if (gap>3.4 || tick-bend_damage>32) return {};
    } else if (tick>76 || tick-bend_seen<18 || gap>3.4 ||
               gun->velocity.x<.1 || scout.hp<=80) return {};
    // Leave a clear passing lane for the friendly mortar.
    for (const auto& ally:allies) {
        if (ally.id==scout.id) continue;
        const Vec rel=scout.pos-ally.pos;
        if (segment_distance(rel,rel+((gun->pos-scout.pos).unit()*.25-ally.velocity)*3.)<.82)
            return {};
    }
    if (!holding || gun->hp<bend_hp) bend_damage=tick;
    bend_seen=tick;
    bend_hp=gun->hp;
    const bool exposed=std::any_of(shots.begin(),shots.end(),[&](const Shot& s) {
        const Vec d=s.pos-scout.pos;
        return segment_distance(d,d+s.dir*3.6)<1.;
    });
    if (!exposed || scout.shielded) {
        pin_tick=tick;
        if (gap<1.15) bend_contact=tick;
    }
    return {gun,gun->pos};
}

}  // namespace zcy
