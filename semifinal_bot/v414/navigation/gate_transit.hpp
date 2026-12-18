#pragma once

#include "../bot.hpp"

namespace zcy {

// With one panel left across a long wall, a heavy can reach the panel
// before it can fire again. Waiting next to the opening can save the
// entire trip around the wall. Do not count a blocked step as a new plan.
inline bool Bot::stage_gate(const Tank& tank, Vec& goal) {
    if (covers.size()!=1 || tick>105 || towers[1-side].locks!=3 || tank.hp<=32) return false;
    const Rect& panel=covers.front().rect;
    const Vec center{panel.x+panel.w*.5,panel.y+panel.h*.5};
    const Vec forward=(towers[1-side].pos-center).unit();
    const double gap=distance(tank.pos,center);
    if (panel.h<3 || gap>3.0 || dot(tank.pos-center,forward)>-.75 ||
        !segment_intersects(tank.pos,towers[1-side].pos,panel) ||
        plan_tower_shot(tank.pos,true,false).impact) return false;
    if (gate_wait_until >= 0 && tick > gate_wait_until) return false;
    for (const Tank& e : enemies)
        if (distance(e.pos,tank.pos)<4.5) return false;
    for (const Shot& shot : shots) {
        const Vec d=shot.pos-tank.pos;
        if (segment_distance(d,d+shot.dir*3.6)<1.2) return false;
    }
    for (const auto& shell : artillery) {
        if (distance(shell.pos,tank.pos)<2.5+.37*shell.ticks) return false;
    }
    goal=center-forward*1.6;
    if (!clear_path(tank.pos,goal)) return false;
    for (const auto& u : allies)
        if (u.id!=tank.id && segment_distance(tank.pos-u.pos,goal-u.pos)<.85) return false;
    // Start the timer only after the lane is safe. Never renew a stalled
    // attempt, including when another vehicle briefly blocks the lane.
    if (gate_wait_until < 0) {
        if (tank.reload>22 || tick>85) return false;
        gate_wait_until=tick+std::max(1,tank.reload)+9;
    }
    return true;
}

}  // namespace zcy
