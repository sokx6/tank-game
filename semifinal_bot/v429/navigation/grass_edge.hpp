#pragma once

#include "../bot.hpp"

namespace zcy {

// When a runner enters grass while already threatening our tower, the
// direct entrance can end at the runner's hull. Use only the last visible
// stride and our own stalled position to estimate the occupied edge.
inline bool Bot::clear_grass_edge(const Tank& scout, Vec& waypoint) {
    for (const Tank& t : enemies) {
        if (t.role != "assault") continue;
        edge_seen = -100;
        edge_blocked = -100;
        if (!t.shielded && distance(t.pos,scout.pos) <= 4.3 &&
            distance(t.pos,towers[side].pos) <= 13.85) {
            edge_seen = tick;
            edge_pos = t.pos;
            edge_course = t.velocity;
        }
        return false;
    }
    const int age = tick-edge_seen;
    const bool following = edge_step == tick-1;
    if (age < 1 || age > 26 || scout.hp <= 24 || !towers[1-side].locks ||
        (!following && stalled_ticks[scout.id] < 2) ||
        plan_tower_shot(scout.pos,false,true).impact ||
        incoming_mortar_targets(scout,4)) return false;
    for (const Shot& s : shots)
        if (segment_distance(s.pos-scout.pos,s.pos+s.dir*2.4-scout.pos) < .9) return false;
    for (const Rect& patch : grass) {
        const auto snap = [&](Vec p, double margin) {
            return Vec{clamp(p.x,patch.x+margin,patch.x+patch.w-margin),
                       clamp(p.y,patch.y+margin,patch.y+patch.h-margin)};
        };
        if (distance(edge_pos,snap(edge_pos,0)) > .39 ||
            distance(scout.pos,snap(scout.pos,0)) < .01) continue;
        Vec contact = following ? edge_aim : snap(edge_pos+edge_course,.06);
        // When a scout leaves a grass component the runner may already
        // be turning back inside it. A legal move cancelled at contact
        // provides a second bearing independent of the old velocity.
        const Vec stride = scout_intent.end-scout_intent.start;
        if (tick-edge_blocked<=17 && distance(scout.pos,edge_anchor)<.04 &&
            distance(blocked_bearing,snap(blocked_bearing,0))<.01) {
            // Turning toward a side entrance can change the command every
            // frame even while both hulls are still touching. Keep the first
            // verified bearing until we move, see the runner or reload.
            contact=blocked_bearing;
        } else if (age<=12 && scout_intent.tick==tick-1 &&
            distance(scout_intent.start,scout.pos)<.02 && stride.length()>.14 &&
            distance(scout.pos,edge_pos)<1.35 && clear_path(scout.pos,scout_intent.end)) {
            bool occupied=false;
            for (const auto* group : {&allies,&enemies})
                for (const auto& u : *group)
                    if (u.id!=scout.id && distance(u.pos,scout_intent.end)<1.06)
                        occupied=true;
            if (!occupied) {
                const Vec ray=(stride.unit()+(edge_pos-scout.pos).unit()).unit();
                const Vec entry=snap(scout.pos+ray*.81,.04);
                if (distance(entry,edge_pos)<=.37*age &&
                    distance(entry,scout_intent.end)<.755 &&
                    distance(entry,scout.pos)>=.76 && free_point(entry) &&
                    clear_shot(scout.pos,entry)) {
                    contact=blocked_bearing=entry;
                    edge_blocked=tick;
                    edge_anchor=scout.pos;
                }
            }
        }
        const double gap = distance(scout.pos,contact);
        if (gap > (following ? 1.65 : 1.08) || gap < .45 ||
            !clear_shot(scout.pos,contact) || resource_blocks(scout.pos,contact)) continue;
        // If the tower pulse displaced the opposing hull, the contact
        // point is still near the edge. Bound the radius by that contact.
        if (!following)
            contact = snap(scout.pos+(contact-scout.pos).unit()*.8,.04);
        const Vec radial = (scout.pos-contact).unit();
        const Vec tangent{-radial.y,radial.x};
        double best = INF;
        for (double sign : {-1.,1.}) {
            const Vec turn = scout.pos + tangent*(sign*.65) + radial*.08;
            if (!clear_path(scout.pos,turn) || enemy_blocks_path(scout,turn)) continue;
            for (int i=0; i<16; ++i) {
                const Vec p = snap(contact+Vec{std::cos(i*PI/8),std::sin(i*PI/8)}*1.1,.12);
                if (distance(p,contact) < .85 || !clear_path(turn,p) ||
                    segment_distance(turn-contact,p-contact) < .78) continue;
                const bool direct = clear_path(scout.pos,p) &&
                    segment_distance(scout.pos-contact,p-contact) >= .78;
                const double cost = direct ? distance(scout.pos,p) : .66+distance(turn,p);
                if (cost < best) { best = cost; waypoint = direct ? p : turn; }
            }
        }
        if (best == INF) {
            // A wall may leave no path around the hull. The straight
            // shot still crosses the grass edge. Require the obstruction
            // to persist at contact distance and an open line of fire.
            if (gap > 1.05 || stalled_ticks[scout.id] < 3 ||
                !clear_path(scout.pos,contact) || enemy_blocks_path(scout,contact)) continue;
            waypoint = scout.pos;
        }
        edge_aim = contact;
        edge_goal = waypoint;
        edge_step = tick;
        return true;
    }
    return false;
}

}  // namespace zcy
