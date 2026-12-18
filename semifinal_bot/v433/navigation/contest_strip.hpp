#pragma once

#include "../bot.hpp"

namespace zcy {

// When both assaults approach the same grass strip, the attacker who
// reaches concealment first can keep shooting at a visible opponent.
// Bring our scout to the accessible end before the runner disappears.
inline bool Bot::contest_strip(const Tank& scout, const Tank* ally, Vec& goal, ScoutCover& chase) {
    if (tick < 34 || tick > 112 || grass.empty() || !ally || scout.hp < 65 ||
        towers[1-side].locks < 3 || incoming_mortar_targets(scout,6) ||
        plan_tower_shot(scout.pos,false,true).impact) return false;
    const Tank* runner = nullptr;
    for (const auto& enemy : enemies)
        if (enemy.role == "assault") runner = &enemy;
    const Vec home = towers[side].pos;
    const Vec toward = (home-towers[1-side].pos).unit();
    if (strip_end < 0) {
        if (!runner || tick > 70 || ally->hp < 48 || runner->shielded ||
            std::abs(ally->pos.y-home.y)<5. || std::abs(runner->pos.y-ally->pos.y)>2.6 ||
            std::abs(scout.pos.y-runner->pos.y)<5. ||
            dot(runner->velocity,toward)<.10 || distance(ally->pos,runner->pos)>8.) return false;
        double best = INF;
        for (const Rect& patch : grass) {
            // Already between the outer edge and centre line: the assault
            // has cleared the patch without help. Don't pull it back.
            Vec center{patch.x+.5*patch.w,patch.y+.5*patch.h};
            if (patch.w < 2. || std::abs(center.y-home.y)<5. ||
                distance(center,ally->pos)>3.5 || dot(center-runner->pos,toward)<1. ||
                std::abs(center.y-runner->pos.y)>1.3 || !clear_path(runner->pos,center)) continue;
            const double edge = center.y + std::copysign(.5*patch.h-.48, center.y-home.y);
            const Vec back = Vec{center.x,edge}+toward*(patch.w*.5-.55);
            if (dot(ally->pos-center,toward)<.0 || patch.h<1.5) continue;
            const Vec front = Vec{center.x,edge}-toward*(patch.w*.5+3.);
            if (!clear_path(ally->pos,back) || !clear_path(back,front)) continue;
            for (double inset : {.45,.65,1.,1.35}) {
                const Vec entry = center - toward*(patch.w*.5-inset);
                const Vec turn{entry.x,scout.pos.y};
                if (!clear_path(scout.pos,turn) || !clear_path(turn,entry) ||
                    segment_distance(turn-ally->pos,entry-ally->pos)<.85) continue;
                const double length = distance(turn,entry)+distance(scout.pos,turn);
                if (length > 10. || length >= best) continue;
                strip_goal = entry;
                strip_back = back;
                strip_front = front;
                strip_bend = turn;
                best = length;
            }
        }
        if (best == INF) return false;
        strip_end = tick + int(4*best)+10;
    }
    if (tick >= strip_end || distance(scout.pos,strip_goal)<.38 ||
        (runner && (distance(scout.pos,runner->pos)<1.4 ||
         dot(runner->pos-strip_goal,toward)>2.5))) return false;
    Vec aim = strip_goal;
    if (!clear_path(scout.pos,aim)) {
        aim = strip_bend;
        if (distance(scout.pos,aim)<.15 || !clear_path(scout.pos,aim)) return false;
    }
    for (const auto& shot : shots) {
        const Vec delta = shot.pos - scout.pos;
        if (!scout.shielded && segment_distance(delta,delta+shot.dir*3.6)<.9) return false;
    }
    strip_tick = tick;
    if (runner) {
        pin_tick = tick;
        chase = {runner,aim};
    } else goal = aim;
    return true;
}

// Coordinate two different entrances. The scout covers the far lip while
// the assault slips behind the patch and continues through the open flank.
inline Vec Bot::take_strip(const Tank& tank, Vec drive, bool boost) {
    if (strip_end < 0 || tick >= strip_end || tank.hp <= 24 ||
        incoming_mortar_targets(tank,5) || plan_tower_shot(tank.pos,false,true).impact)
        return drive;
    const Vec toward = (towers[1-side].pos-towers[side].pos).unit();
    if (dot(tank.pos-strip_front,toward) > -.1) return drive;
    const Vec aim = clear_path(tank.pos,strip_front) &&
        std::abs(tank.pos.y-strip_back.y)<.22 ? strip_front : strip_back;
    if (!clear_path(tank.pos,aim) || dot(aim-tank.pos,toward)<-.65) return drive;
    const Vec delta = aim-tank.pos;
    const double speed = next_move_speed(tank,boost);
    const Vec cmd = delta.unit()*std::min(1.,delta.length()*10./speed);
    double heading = tank.heading;
    const Vec next = drive_position(tank.pos,drive_step(cmd,heading,speed));
    for (const auto& shot : shots) {
        const Vec r = shot.pos-tank.pos;
        if (segment_distance(r,shot.pos+shot.dir*2.4-next)<.63) return drive;
    }
    return cmd;
}

}  // namespace zcy
