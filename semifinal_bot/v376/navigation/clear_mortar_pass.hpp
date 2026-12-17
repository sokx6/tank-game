#pragma once

#include "../bot.hpp"

namespace zcy {

// Keep the mortar on the safe edge of a narrow pass. Calls to
// steer_flank preserve the normal response to direct and indirect fire.
inline Vec Bot::clear_mortar_pass(const Tank& tank, Vec drive, bool boost) const {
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
