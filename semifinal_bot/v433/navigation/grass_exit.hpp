#pragma once

#include "../bot.hpp"

namespace zcy {

// A runner can block the entrance to its grass tile. Every tile in the
// edge-connected component gives the same vision. Step in from the side
// instead of pushing into the last visible position of the runner.
inline bool Bot::reenter_patch(const Tank& scout, Vec& waypoint) {
    if (tick-trail_tick > 10 || distance(scout.pos,trail_pos) > 2.3 ||
        !shots.empty() || !artillery.empty()) return false;
    const auto contains = [](const Rect& r, Vec p) {
        return p.x >= r.x && p.x < r.x+r.w && p.y >= r.y && p.y < r.y+r.h;
    };
    std::vector<const Rect*> group;
    for (const Rect& r : grass) {
        if (contains(r,scout.pos)) return false;
        if (contains(r,trail_pos)) group.push_back(&r);
    }
    double best = INF;
    for (size_t i=0; i<group.size(); ++i) {
        const Rect& r = *group[i];
        for (const Rect& t : grass) {
            const double x = std::min(r.x+r.w,t.x+t.w)-std::max(r.x,t.x);
            const double y = std::min(r.y+r.h,t.y+t.h)-std::max(r.y,t.y);
            if (x < 0 || y < 0 || (x == 0 && y == 0)) continue;
            if (std::find(group.begin(),group.end(),&t) == group.end()) group.push_back(&t);
        }
        const Vec p{clamp(scout.pos.x,r.x+.16,r.x+r.w-.16),
                    clamp(scout.pos.y,r.y+.16,r.y+r.h-.16)};
        const double gap = distance(p,scout.pos);
        if (gap >= best || gap > 1.35 || !clear_path(scout.pos,p) ||
            !clear_shot(p,trail_pos) || enemy_blocks_path(scout,p) ||
            segment_distance(scout.pos-trail_pos,p-trail_pos) < .80) continue;
        best = gap;
        waypoint = p;
    }
    if (best == INF) return false;
    grass_reentry = waypoint;
    reentry_tick = tick;
    return true;
}

// A wounded runner can disappear one cell beyond a bend. The scout must
// enter the same patch to see it again. Bound the search by the last
// sighting, not by the last step taken toward the patch.
inline bool Bot::follow_grass_exit(const Tank& scout, Vec& waypoint) {
    const Tower& target = towers[1-side];
    const Tower& home = towers[side];
    for (const Tank& runner : enemies) {
        if (runner.role != "assault") continue;
        trail_tick = -100;
        if (runner.hp <= 32 && !runner.shielded && distance(scout.pos,runner.pos) < 4.6 &&
            distance(home.pos,runner.pos) <= 14.5) {
            trail_tick = tick;
            trail_pos = runner.pos;
            trail_velocity = runner.velocity;
        }
        return false;
    }
    const int elapsed = tick - trail_tick;
    if (elapsed < 1 || elapsed > 22 || scout.hp <= 24 || target.locks == 0) return false;
    const TowerShot lane = plan_tower_shot(scout.pos,false,true);
    if (lane.impact && target.hp - 75*target.locks <= 10 && target.shield <= lane.impact)
        return false;
    if (!lane.impact && reenter_patch(scout,waypoint)) return true;
    // The home tower can push the attacker into a patch on the frame
    // it vanishes. Only consider patches touching its last known path.
    Vec expected = trail_pos + trail_velocity;
    if (home.shield >= 30-elapsed && distance(home.pos,expected) <= 9.) {
        const Vec outward = (expected-home.pos).unit();
        for (int n=0; n<25 && clear_path(expected,expected+outward*.2); ++n)
            expected = expected+outward*.2;
    }
    double best = INF;
    for (const Rect& patch : grass) {
        const auto snap = [&](Vec p, double margin) {
            return Vec{clamp(p.x,patch.x+margin,patch.x+patch.w-margin),
                       clamp(p.y,patch.y+margin,patch.y+patch.h-margin)};
        };
        if (std::min(distance(expected,snap(expected,0)),distance(trail_pos,snap(trail_pos,0))) > .39)
            continue;
        if (distance(scout.pos,snap(scout.pos,0)) < .01) {
            trail_tick = -100;
            return false;
        }
        Vec entry = snap(scout.pos,.2);
        if (!free_point(entry) || distance(scout.pos,entry) > 5.2) continue;
        const auto consider = [&](Vec corner) {
            const double cost = distance(scout.pos,corner)+distance(corner,entry);
            if (cost >= best || cost > (25-elapsed)*.25 || !clear_path(scout.pos,corner) ||
                !clear_path(corner,entry) || enemy_blocks_path(scout,corner)) return;
            best = cost;
            waypoint = corner;
        };
        consider(entry);
        if (best <= distance(scout.pos,entry)+.01) continue;
        for (const Rect& wall : obstacles) {
            for (double x : {wall.x-.45,wall.x+wall.w+.45})
                for (double y : {wall.y-.45,wall.y+wall.h+.45})
                    if (distance(scout.pos,{x,y}) > .12) consider({x,y});
        }
    }
    if (best == INF) return false;
    trail_step = tick;
    return true;
}

}  // namespace zcy
