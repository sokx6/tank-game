#pragma once

#include "../bot.hpp"

namespace zcy {

// A surviving scout can shoot through an entire tower phase. On the
// return from a mark, use a short opening against it before spending
// the reload on an undamaged heavy behind a supply station.
inline bool Bot::finish_passing_scout(const Tank& scout, Vec origin, DuelShot& shot) {
    if (scout.reload>4 || scout.hp<=24 || towers[1-side].locks==0) return false;
    const Tank* mark=nullptr;
    for (const auto& enemy : enemies) {
        if (enemy.role=="scout" && enemy.hp<=16 && !enemy.shielded &&
            distance(enemy.pos,origin)<4.8) mark=&enemy;
        if (enemy.role=="assault" && (distance(enemy.pos,origin)<3.5 ||
            distance(enemy.pos,towers[side].pos)<11.5)) return false;
        if (enemy.id==shot.target_id && enemy.role!="scout" &&
            enemy.hp<=shot.damage && !enemy.shielded) return false;
    }
    if (!mark) return false;
    const Vec d=mark->pos-origin;
    DuelShot finish=duel_shot(scout,origin,*mark);
    if (d.length()>=.5 && d.length()<1.72 && scout.reload<=1 &&
        clear_shot(origin,mark->pos) &&
        !resource_blocks(origin,mark->pos-d.unit()*.42,.02))
        finish={mark->pos,16.,1,16.,mark->id};
    if (finish.impact && finish.impact<=5 && !resource_blocks(origin,
        finish.aim-(finish.aim-origin).unit()*.42,.02)) {
        shot=finish;
        return true;
    }
    // When the mark is crossing a station, keep tracking for at most
    // three ticks. Require a projected clear exit before holding fire.
    if (tick>scout_hold_end && tick-scout_hold_end<15) return false;
    if (d.length()>3.8 || !resource_blocks(origin,mark->pos,.02)) return false;
    for (int i=1; i<=4; ++i) {
        const Vec p=mark->pos+mark->velocity*i;
        if (!free_point(p) || !clear_shot(origin,p) ||
            resource_blocks(origin,p-(p-origin).unit()*.42,.02)) continue;
        if (tick>scout_hold_end) scout_hold_end=tick+2;
        shot={p,0.,0,0.,mark->id};
        return true;
    }
    return false;
}

}  // namespace zcy
