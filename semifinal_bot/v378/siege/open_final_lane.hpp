#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout can screen the last two phases even when the terrain is open.
// Choose a turn that can expose the rim if it holds or if it follows us.
inline Vec Bot::open_final_lane(const Tank& tank, Vec preferred, bool boost) const {
    const Tower& goal = towers[1-side];
    // While the shield outlasts the entire nine-step search and flight,
    // preserve the normal evasion instead of making an exposed turn.
    const int flight = std::max(1,int(std::ceil((distance(tank.pos,goal.pos)-1.85)/1.2)));
    if (goal.locks > 1 || goal.shield > 9 + flight || incoming_mortar_targets(tank, 5) ||
        !plan_tower_shot(tank.pos,false,false).impact ||
        plan_tower_shot(tank.pos,false,true).impact) return preferred;
    const Tank* scout = nullptr;
    for (const auto& enemy : enemies)
        if (enemy.role == "scout" && distance(enemy.pos,tank.pos) < 1.85)
            scout = &enemy;
    if (!scout) return preferred;
    for (const auto& shot : shots) {
        const Vec start = shot.pos-tank.pos;
        if (segment_distance(start,start+shot.dir*4.8) < 1.6) return preferred;
    }
    const double speed = next_move_speed(tank,boost);
    const auto score = [&](Vec dir, bool chase) {
        double h = tank.heading, sh = scout->heading;
        Vec p = tank.pos, other = scout->pos;
        double best = -INF;
        for (int i = 1; i <= 9; ++i) {
            const Vec q = drive_position(p,drive_step(dir,h,std::max(2.5,speed-.05625*(i-1))));
            const Vec next = chase ? drive_position(other,drive_step((p-other).unit(),sh,
                std::max(2.5, scout->speed-.05625*i))) : other;
            if (segment_distance(p-other,q-next) >= .76) {
                for (const auto& ally : allies) {
                    if (ally.id != tank.id && segment_distance(p-ally.pos,q-ally.pos) < .76)
                        return best;
                }
                p = q;
                other = next;
            }
            if (i < std::min(tank.reload,7)) continue;
            const Vec offset = goal.pos-p;
            const double gap = offset.length();
            if (gap <= 1.35 || gap > 13.85) continue;
            const Vec forward = offset.unit();
            const Vec side{-forward.y,forward.x};
            for (double reach : {-1.27, 0., 1.27}) {
                const double along = std::sqrt(gap*gap-reach*reach);
                const double entry = along-std::sqrt(1.35*1.35-reach*reach);
                if (entry > 12.5) continue;
                const Vec ray = (forward*along+side*reach)*(1./gap);
                const Vec end = p+ray*entry;
                if (!clear_shot(p,end,.04) || resource_blocks(p,end,.02)) continue;
                const double space = segment_distance(p+ray*.5-other,end-other);
                const double value = 8*std::min(.9,space) - .4*i
                    - .15*gap + (space>.5 ? 8 : 0);
                best = std::max(best,value);
            }
        }
        return best;
    };
    Vec choice = preferred;
    double best = -INF;
    for (int i=-1; i<16; ++i) {
        const Vec dir = i < 0 ? preferred : Vec{std::cos(i*PI/8),std::sin(i*PI/8)};
        const double a = score(dir,true), b = score(dir,false);
        const double value = std::min(a,b) + .4*a + .15*b;
        if (value > best) { best = value; choice = dir; }
    }
    return choice;
}

}  // namespace zcy
