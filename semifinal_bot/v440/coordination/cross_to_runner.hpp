#pragma once

#include "../bot.hpp"

namespace zcy {

// A runner on the other side of a wall can be visible for only a few
// frames before entering grass. Aim for the home side of its lane, not
// the point where we last saw it. The usual close mark has first refusal.
inline bool Bot::cross_to_runner(const Tank& scout, Vec& point, ScoutCover& chase) {
    if (tick < 28 || tick > 105 || scout.hp <= 48 || towers[1-side].locks < 3 ||
        plan_tower_shot(scout.pos, false, true).impact) return false;
    const Tank* runner = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role == "assault") runner = &foe;
    const bool following = tick - crossing_seen <= 10;
    if (crossing_start >= 0 && tick - crossing_start > 42) return false;
    if (runner) {
        const Vec home = towers[side].pos - runner->pos;
        const Vec offset = scout.pos - runner->pos;
        const double gap = offset.length();
        if (runner->shielded || gap < 3.2 || gap > 12.05 || home.length() > 21 ||
            (!following && (std::abs(offset.y) < 4.5 || home.length() < 13 ||
                dot(runner->velocity, home.unit()) < .04))) return false;
        if (!following) {
            // On the same flank the normal approach will meet the runner
            // head on. Do not steer around a wall already separating us
            // from the centre, unless we can resume a nearby damaged mark.
            const bool adjacent = gap <= 6 && runner->hp < 100;
            if (!adjacent) {
                const double lateral = scout.pos.y - towers[side].pos.y;
                if (std::abs(home.y) <= 2. || lateral * home.y <= 0.) return false;
                Vec lane;
                double due = INF;
                if (nearby_firing_lane(scout, lane, &due) && due <= 15.) return false;
            }
            if (crossing_start < 0) crossing_start = tick;
        }
        crossing_seen = tick;
        if (!following || tick - crossing_turn >= 4) {
            // Reduce the lead at a bend. Never project through a wall.
            crossing_mark = runner->pos;
            for (int dt : {12, 8, 4}) {
                const Vec next = runner->pos + runner->velocity * dt;
                if (clear_path(runner->pos, next)) { crossing_mark = next; break; }
            }
            const Vec inside = crossing_mark + home.unit() * 1.05;
            if (clear_path(crossing_mark, inside)) crossing_mark = inside;
        }
    } else if (!following || distance(scout.pos, crossing_mark) < 1.2) return false;

    if (clear_path(scout.pos, crossing_mark)) {
        crossing_goal = crossing_mark;
        crossing_turn = -100;
    } else if (tick - crossing_turn >= 4 || distance(scout.pos, crossing_goal) < .4 ||
               !clear_path(scout.pos, crossing_goal)) {
        // Supplying a defensive target keeps the route out of destructible
        // gates. During a short loss of vision only follow an existing leg.
        if (!runner) return false;
        std::vector<int> gates;
        crossing_goal = route(scout, runner, {}, gates, &crossing_mark);
        crossing_turn = tick;
    }
    if (distance(scout.pos, crossing_goal) < .1) return false;
    if (runner) chase = {runner, crossing_goal};
    else point = crossing_goal;
    return true;
}

}  // namespace zcy
