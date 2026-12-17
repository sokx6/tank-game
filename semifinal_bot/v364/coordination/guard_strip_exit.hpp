#pragma once

#include "../bot.hpp"

namespace zcy {

// Once our runner has passed the grass, do not turn it back. If an
// opposing runner is about to enter the vacated strip, send the scout
// to the home end. Crossing into cover can remove the runner from shared
// vision before the scout has completed the turn.
inline bool Bot::guard_strip_exit(const Tank& scout, const Tank* ally,
                                  Vec& goal, ScoutCover& chase) {
    const Tower& home = towers[side];
    const Vec toward = (home.pos-towers[1-side].pos).unit();
    if (tick < 38 || tick > 114 || scout.hp < 64 || grass.empty() ||
        towers[1-side].locks < 3 || plan_tower_shot(scout.pos,false,true).impact ||
        incoming_mortar_targets(scout,5)) return false;
    const Tank* runner = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role=="assault") runner=&foe;
    if (guard_end < 0) {
        if (!ally || !runner || tick > 72 || std::abs(ally->pos.y-home.pos.y) < 6. ||
            std::abs(ally->pos.y-runner->pos.y)>1.8 || dot(runner->velocity,toward)<.10 ||
            distance(ally->pos,runner->pos)>6. || std::abs(scout.pos.y-runner->pos.y)<4.)
            return false;
        double best = INF;
        for (const Rect& r : grass) {
            const Vec center{r.x+.5*r.w,r.y+.5*r.h};
            if (r.w<2. || r.h<1.5 || dot(center-ally->pos,toward)<.1 ||
                std::abs(runner->pos.y-center.y)>.5*r.h+.45 ||
                std::abs(ally->pos.x-center.x)>4.) continue;
            const double ahead = dot(center-runner->pos,toward);
            if (ahead < 1. || ahead>6. || !clear_path(runner->pos,center)) continue;
            const Vec exit=center+toward*(.5*r.w-.4);
            const double eta=(ahead+.5*r.w)/.25;
            for (double dx : {.45,.65,.95,1.35}) {
                Vec approach = center-toward*(.5*r.w-dx);
                approach.y=clamp(runner->pos.y,r.y+.42,r.y+r.h-.42);
                if (!clear_path(approach,exit)) continue;
                // The shortest turn may already be several cells along
                // the wall. Avoid steering back to the initial row after
                // a short interruption by a projectile.
                for (int j=0; j<=10; ++j) {
                    const Vec corner{approach.x, scout.pos.y+(approach.y-scout.pos.y)*j/10.};
                    if (!clear_path(scout.pos,corner) || !clear_path(corner,approach)) continue;
                    double travel = distance(scout.pos,corner)+distance(corner,approach);
                    if (travel/.25>eta+8 || travel>=best) continue;
                    best=travel;
                    guard_bend=corner;
                    guard_entry=approach;
                    guard_exit=exit;
                }
            }
        }
        if (best==INF) return false;
        guard_end=tick+int(std::ceil(best*4))+13;
    }
    if (tick>=guard_end) return false;
    if (distance(scout.pos,guard_entry)<.32 ||
        (runner && (distance(scout.pos,runner->pos)<1.6 ||
                    dot(runner->pos-guard_exit,toward)>1.))) {
        guard_end=tick;
        return false;
    }
    const Vec aim = clear_path(scout.pos,guard_entry) ? guard_entry : guard_bend;
    if (std::abs(aim.y-guard_entry.y) > std::abs(scout.pos.y-guard_entry.y)+.1)
        return false;
    if (distance(scout.pos,aim)<.08 || !clear_path(scout.pos,aim)) return false;
    for (const auto& shot : shots) {
        const Vec p=shot.pos-scout.pos;
        if (!scout.shielded && segment_distance(p,p+shot.dir*3.6)<.9) return false;
    }
    strip_tick=tick;
    if (runner) {
        pin_tick=tick;
        chase={runner,aim};
    } else goal=aim;
    return true;
}

}  // namespace zcy
