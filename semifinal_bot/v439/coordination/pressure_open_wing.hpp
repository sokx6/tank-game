#pragma once

#include "../bot.hpp"

namespace zcy {

// Two columns contesting one gap can stop all four vehicles. Use the
// other flank to start the tower race while both attackers are occupied.
inline bool Bot::pressure_open_wing(const Tank& scout) {
    if (tick < 23 || tick > 128 || scout.hp <= 80 || towers[1-side].locks != 3 ||
        obstacles.size() == walls.size() || runner_close >= 0) return false;
    const Tank *front = nullptr, *rear = nullptr;
    for (const auto& t : allies) {
        if (t.role == "heavy") front = &t;
        if (t.role == "assault") rear = &t;
    }
    if (!front || !rear) return false;
    const Vec home = towers[side].pos;
    const Vec axis = (towers[1-side].pos-home).unit();
    if (dot(rear->pos-front->pos,axis) > 0.) std::swap(front,rear);
    const double wing = front->pos.y>home.y ? 1. : -1.;
    if (wing*(rear->pos.y-home.y) < 1.1 || wing*(front->pos.y-home.y) < 3.) return false;
    if (column_start<0 && (tick>67 || wing*(scout.pos.y-home.y)>-2.5 ||
                           distance(rear->pos,front->pos)>7.5)) return false;
    // Don't abandon the open flank just because our pair moved together.
    // Wait for shared vision to confirm a heavy on a collision course.
    bool opposite_scout = false;
    const Tank* runner = nullptr;
    const Tank* heavy = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role == "scout" && wing*(foe.pos.y-home.y)<-2.) opposite_scout = true;
        if (foe.role == "assault") {
            if (wing*(foe.pos.y-home.y)<1. || distance(scout.pos,foe.pos)<6.) return false;
            runner=&foe;
        }
        if (foe.role == "heavy" && wing*(foe.pos.y-home.y)>2. &&
            std::abs(front->pos.y-foe.pos.y)<2.5 && dot(foe.pos-front->pos,axis)>.5 &&
            distance(front->pos,foe.pos)<7.) heavy=&foe;
    }
    if (column_start < 0) {
        if (!opposite_scout || !runner || !heavy || distance(runner->pos,heavy->pos) >= 4.5)
            return false;
        column_start = tick;
    }
    return tick-column_start < 63;
}

}  // namespace zcy
