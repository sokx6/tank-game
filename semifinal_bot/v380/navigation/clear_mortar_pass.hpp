#pragma once

#include "../bot.hpp"

namespace zcy {

// Keep the mortar on the safe edge of a narrow pass. Calls to
// steer_flank preserve the normal response to direct and indirect fire.
inline Vec Bot::clear_mortar_pass(const Tank& tank, Vec drive, bool boost) const {
    // At the lake bridge the scout may force repeated cancelled steps.
    // Clear the outer bend without crossing the lower pier at (20,13).
    if (side==1 && field_name==u8"东九·湖光" && tick>=40 && tick<140 &&
        tank.pos.y>11.25 && tank.pos.y<13.7 && tank.pos.x>14.6 && tank.pos.x<21.4 &&
        towers[0].locks==3 && !incoming_mortar_targets(tank,6)) {
        for (const Tank& marker:enemies) {
            const double gap=tank.pos.x-marker.pos.x;
            if (marker.role!="scout" || gap<-.15 || gap>6.5 ||
                marker.pos.y<10.75 || marker.pos.y>13.9) continue;
            if (gap>1.25 && marker.pos.y>11.65 && marker.pos.y<12.6 &&
                marker.velocity.x>.11 && tank.pos.x>18.2 && tank.pos.x<20.7) {
                const Vec exit{18.42,13.56};
                const Vec bend=clear_path(tank.pos,exit) ? exit : Vec{19.64,12.65};
                if (clear_path(tank.pos,bend)) return steer_flank(tank,bend,drive,boost);
            }
            const double eta=std::clamp(gap/std::max(.15,.25+marker.velocity.x),0.,7.);
            const double y=marker.pos.y+eta*marker.velocity.y;
            const double lane=y>12.28 ? 11.42 : 13.55;
            const Vec bend{tank.pos.x-std::clamp(gap*.44,.32,1.6),lane};
            if (!clear_path(tank.pos,bend)) continue;
            return steer_flank(tank,bend,drive,boost);
        }
    }
    // Use the two spawn lanes instead of crossing the middle in tandem.
    // Fire across the void while the runner approaches on the lower bank.
    if (side==1 && field_name==u8"光谷·屋顶花园" && tick<105 &&
        tank.pos.x>11.5 && tank.pos.y<9.8 && tank.hp>24 &&
        towers[0].locks==3 && !plan_tower_shot(tank.pos,true,true).impact) {
        // The wall ends above x=18. Turn immediately after it if a
        // visible scout is guarding the lower edge of the shelf.
        if (tank.pos.x<20.2 && tank.pos.x>14.6 &&
            std::any_of(enemies.begin(),enemies.end(),[&](const Tank& enemy) {
                return enemy.role=="scout" && enemy.pos.y>5.6 && enemy.pos.y<8.3 &&
                    enemy.pos.x<tank.pos.x+.35 && enemy.pos.x>tank.pos.x-6.5;
            })) {
            for (const Vec point:{Vec{14.55,4.58},Vec{15.8,4.75},Vec{17.55,5.42}}) {
                if (point.x>tank.pos.x-.05 || !clear_path(tank.pos,point)) continue;
                return steer_flank(tank,point,drive,boost);
            }
        }
        constexpr Vec shelf[]={{11.05,6.45},{14.58,6.08},{16.72,6.20},
                              {19.58,6.26},{22.1,6.5},{23.6,7.48},
                              {25.55,7.98},{27.6,8.06}};
        for (const Vec point:shelf) {
            if (point.x>tank.pos.x-.10 || !clear_path(tank.pos,point) ||
                enemy_blocks_path(tank,point)) continue;
            return steer_flank(tank,point,drive,boost);
        }
    }
    if (side==1 && field_name==u8"喻园·折线草廊" && tick>=27 && tick<84 &&
        tank.pos.x>15.6 && tank.pos.x<25.6 && tank.pos.y>8. && tank.pos.y<10.85) {
        // Keep travelling during the first reload. Reversing near the
        // grass gives their shield enough time to cap the upper corridor.
        const Vec path[] = {{15.45,10.42},{16.7,10.50},{20.35,9.52},{21.55,8.57}};
        for (const Vec point:path) {
            if (point.x>tank.pos.x-.15 || !clear_path(tank.pos,point) ||
                enemy_blocks_path(tank,point)) continue;
            return steer_flank(tank,point,drive,boost);
        }
    }
    // The station wall ends at y=8. A scout turning up from mid can stop
    // the heavy exactly as the normal steering turns toward the tower.
    // Clear its projected intercept before resuming the diagonal.
    if (side!=1 || field_name!=u8"珞喻·雨夜车站" || tick<47 || tick>85 ||
        tank.pos.x<15.55 || tank.pos.x>19.65 || tank.pos.y<8.35 || tank.pos.y>9.2 ||
        incoming_mortar_targets(tank,6)) return drive;
    for (const Tank& enemy:enemies) {
        if (enemy.role!="scout" || enemy.pos.x<15.5 || enemy.pos.x>18.0 ||
            enemy.pos.y<9.1 || enemy.pos.y>12.7) continue;
        const double eta=std::clamp((tank.pos.x-enemy.pos.x)*4.,0.,12.);
        if (enemy.pos.y+enemy.velocity.y*eta>10.15) continue;
        const Vec exit{15.2,8.445};
        if (!clear_path(tank.pos,exit)) continue;
        return steer_flank(tank,exit,drive,boost);
    }
    return drive;
}

}  // namespace zcy
