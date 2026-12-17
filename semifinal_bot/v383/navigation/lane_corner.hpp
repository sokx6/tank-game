#pragma once

#include "../bot.hpp"

namespace zcy {

// Nearest along the recorded polyline does not mean past a wall corner.
// Try a short, two-leg connection before abandoning an opening. Either
// leg can fail the swept body test despite both endpoints being free.
inline bool Bot::round_lane_corner(const Tank& tank, int index, Vec& goal) const {
    if (index < 1 || index >= 32 || !team_lane || tick < 15) return false;
    const auto path = team_lane->points[1];
    if (distance(tank.pos, path[index]) > 1.5 ||
        clear_path(tank.pos, path[index+1])) return false;
    double best = INF;
    for (int i = std::min(32,index+4); i > index; --i) {
        const Vec exit = path[i];
        if (!free_point(exit) || distance(exit,tank.pos) > 4) continue;
        auto consider = [&](Vec corner) {
            const double travel = distance(tank.pos, corner);
            if (travel < .09 || travel > 2.25 || !clear_path(tank.pos, corner) ||
                !clear_path(corner, exit) || enemy_blocks_path(tank, corner)) return;
            for (const auto& a : allies) {
                if (a.id != tank.id && segment_distance(tank.pos-a.pos,
                    corner-a.pos-a.velocity*std::min(4., travel*4)) < .79) return;
            }
            // Prefer a corner with room to begin turning the hull.
            const Vec in = (corner - tank.pos).unit(), out = (exit-corner).unit();
            const double cost = travel + distance(corner, exit) +
                .4 * (1-dot(in,out)) + (free_point(corner,.48) ? 0 : .24);
            if (cost < best) { best = cost; goal = corner; }
        };
        consider(path[index]);
        for (const auto& r : obstacles) {
            if (std::abs(tank.pos.x-clamp(tank.pos.x,r.x,r.x+r.w)) > 2.7 ||
                std::abs(tank.pos.y-clamp(tank.pos.y,r.y,r.y+r.h)) > 2.7) continue;
            for (double x : {r.x-.46, r.x+r.w+.46})
                for (double y : {r.y-.46, r.y+r.h+.46}) consider({x,y});
        }
        if (best < INF) return true;
    }
    return false;
}

}  // namespace zcy
