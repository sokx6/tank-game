#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout may arrive at the mouth of a one-cell passage before we
// complete a turn. Look for a route beyond the other end of the wall.
inline bool Bot::pass_outside_pocket(const Tank& tank, Vec& direction, bool boost) {
    if (tick < 35 || tick > 145 || towers[1-side].locks < 3 ||
        distance(tank.pos,towers[1-side].pos) <= 11.5 ||
        incoming_mortar_targets(tank,6)) return false;
    for (const auto& shot : shots) {
        const Vec p = shot.pos - tank.pos;
        if (segment_distance(p,p+shot.dir*4.8)<1.65) return false;
    }
    const int x = int(tank.pos.x), y = int(tank.pos.y);
    if (tick >= outside_until) {
        const Tank* marker = nullptr;
        for (const auto& e : enemies) {
            if (e.role == "scout" && distance(e.pos,tank.pos) < 5.5 &&
                !clear_path(tank.pos,e.pos)) marker = &e;
        }
        if (!marker) return false;
        // Consider only the mouths of long dead ends. A short notch is
        // usually safe to pass with the regular movement planner.
        bool contested = false;
        for (int j=std::max(0,y-4); j<=std::min(height-1,y+4); ++j)
            for (int i=std::max(0,x-4); i<=std::min(width-1,x+4); ++i) {
                const int n = pocket_exit[i+j*width];
                if (n < 0 || pocket_exit[n] < 0) continue;
                const Vec neck{n%width+.5,n/width+.5};
                if (distance(neck,marker->pos)<4.5 && distance(neck,tank.pos)<4.5)
                    contested = true;
            }
        if (!contested) return false;
        const Vec forward = (towers[1-side].pos-tank.pos).unit();
        const Vec across{-forward.y,forward.x};
        const double side_gap = dot(marker->pos-tank.pos,across);
        if (std::abs(side_gap)<.7) return false;
        double best = INF;
        for (int j=std::max(0,y-5); j<=std::min(height-1,y+5); ++j)
            for (int i=std::max(0,x-5); i<=std::min(width-1,x+5); ++i) {
                const Vec p{i+.5,j+.5};
                if (dot(p-marker->pos,across)*side_gap < .35 ||
                    distance(tank.pos,p)>5 || !clear_path(tank.pos,p) ||
                    segment_distance(tank.pos-marker->pos,p-marker->pos)<1.2) continue;
                for (const Vec axis : {Vec{1,0},Vec{-1,0},Vec{0,1},Vec{0,-1}}) {
                    if (dot(axis,forward)<.6) continue;
                    for (int length : {5,4,3}) {
                        const Vec q = p+axis*length;
                        if (q.x<0 || q.x>=width || q.y<0 || q.y>=height ||
                            !clear_path(p,q) || segment_distance(p-marker->pos,q-marker->pos)<.9)
                            continue;
                        const int remain = steps_to_siege[int(q.x)+int(q.y)*width];
                        if (remain >= steps_to_siege[x+y*width]) continue;
                        const double cost = distance(tank.pos,p) + length + 1.3*remain
                            - .5*std::min(2.,distance(marker->pos,p));
                        if (cost<best) { best=cost; outside_corner=p; outside_exit=q; }
                    }
                }
            }
        if (best == INF) return false;
        outside_until = tick+40;
    }
    if (distance(tank.pos,outside_corner)<.3 || clear_path(tank.pos,outside_exit))
        outside_corner=outside_exit;
    const Vec leg = outside_corner-tank.pos;
    if (leg.length()<.2 || !clear_path(tank.pos,outside_corner)) {
        outside_until=-1;
        return false;
    }
    for (const auto& ally : allies)
        if (ally.id != tank.id && segment_distance(tank.pos-ally.pos,outside_corner-ally.pos)<.8)
            return false;
    direction=leg.unit()*std::min(1.,10*leg.length()/next_move_speed(tank,boost));
    return true;
}

}  // namespace zcy
