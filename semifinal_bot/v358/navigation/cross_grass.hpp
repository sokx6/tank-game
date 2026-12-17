#pragma once

#include "../bot.hpp"

namespace zcy {

// A heavy approaching two opponents can't stop to trade while reloading.
// Enter grass before either is ready, with a way out toward the tower.
inline Vec Bot::cross_grass(const Tank& heavy, Vec drive, bool boost) {
    const Vec tower = towers[1-side].pos;
    const double range = distance(heavy.pos, tower);
    if (range <= 11.5 || range > 18.5 || tick > 140 || grass.empty()) return drive;
    for (const auto& shot : shots) {
        const Vec d = shot.pos-heavy.pos;
        if (segment_distance(d,d+shot.dir*3.6) < 1.25) return drive;
    }
    if (incoming_mortar_targets(heavy,5)) return drive;
    const double speed = next_move_speed(heavy, boost);
    const auto occupied = [&](Vec p, Vec q) {
        for (const auto* group : {&allies,&enemies})
            for (const Tank& unit : *group)
                if (unit.id != heavy.id && segment_distance(p-unit.pos,q-unit.pos) < .79)
                    return true;
        return false;
    };
    if (tick < grass_cross_until) {
        if (distance(heavy.pos, grass_turn) < .23) grass_turn = grass_departure;
        const Vec delta = grass_turn-heavy.pos;
        if (delta.length() > .2 && clear_path(heavy.pos, grass_turn) &&
            !occupied(heavy.pos, grass_turn))
            return delta.unit()*std::min(1., 10*delta.length()/speed);
        grass_cross_until = -1;
        return drive;
    }
    if (tick < grass_cross_retry || heavy.reload < 12 || heavy.hp > 84) return drive;
    const Tank* runner = nullptr;
    const Tank* mortar = nullptr;
    for (const auto& foe : enemies) {
        if (distance(foe.pos, heavy.pos) > 5.5 || !foe.reload_known) continue;
        if (foe.role == "assault") runner = &foe;
        if (foe.role == "heavy") mortar = &foe;
    }
    if (!runner || !mortar || !clear_shot(runner->pos, heavy.pos)) return drive;
    const int deadline = std::min(runner->reload, mortar->reload);
    if (deadline < 4 || deadline > 15) return drive;
    const Vec toward = (tower-heavy.pos).unit();
    double best = -INF;
    for (const Rect& r : grass) {
        const Vec near{clamp(heavy.pos.x,r.x,r.x+r.w),clamp(heavy.pos.y,r.y,r.y+r.h)};
        if (distance(heavy.pos,near) > .25*deadline || distance(heavy.pos,near) < .1) continue;
        // A visible opponent in the same connected grass shares our position.
        // Also reject a patch a nearby unit is about to enter.
        std::vector<const Rect*> patch{&r};
        bool exposed = false;
        for (size_t i = 0; i < patch.size() && !exposed; ++i) {
            const Rect& tile = *patch[i];
            for (const auto& foe : enemies)
                if (segment_intersects(foe.pos, foe.pos + foe.velocity*4, tile)) exposed = true;
            for (const Rect& other : grass) {
                double w = std::min(tile.x+tile.w,other.x+other.w)-std::max(tile.x,other.x);
                double h = std::min(tile.y+tile.h,other.y+other.h)-std::max(tile.y,other.y);
                if (w >= 0 && h >= 0 && w+h > 0 &&
                    std::find(patch.begin(),patch.end(),&other) == patch.end())
                    patch.push_back(&other);
            }
        }
        if (exposed) continue;
        for (double x : {r.x+.45, r.x+r.w*.5, r.x+r.w-.45}) {
            for (double y : {r.y+.45, r.y+r.h-.45}) {
                const Vec bend{x,y};
                if (!clear_path(heavy.pos,bend) || occupied(heavy.pos,bend)) continue;
                double heading = heavy.heading;
                Vec p = heavy.pos;
                int enters = 0;
                for (int i=1; i<=deadline; ++i) {
                    const Vec step = drive_step((bend-p).unit(),heading,std::max(2.5,speed-.05625*(i-1)));
                    p = drive_position(p,step);
                    if (p.x > r.x+.02 && p.x < r.x+r.w-.02 && p.y > r.y+.02 && p.y < r.y+r.h-.02) {
                        enters = i;
                        break;
                    }
                }
                if (!enters) continue;
                // Check the exit as well, to avoid taking cover in a dead end.
                for (double turn : {0., -.4, .4, -.8, .8}) {
                    const Vec across{-toward.y,toward.x};
                    const Vec exit = bend + (toward*std::cos(turn)+across*std::sin(turn))*2.5;
                    const double gain = range-distance(exit,tower);
                    if (gain < .55 || !clear_path(bend,exit) || occupied(bend,exit)) continue;
                    const double score = gain + .4*distance(bend,runner->pos) - .18*enters;
                    if (score > best) {
                        best = score;
                        grass_turn = bend;
                        grass_departure = exit;
                    }
                }
            }
        }
    }
    if (best == -INF) return drive;
    grass_cross_until = tick + std::min(23,heavy.reload-1);
    grass_cross_retry = tick + 35;
    return (grass_turn-heavy.pos).unit();
}

}  // namespace zcy
