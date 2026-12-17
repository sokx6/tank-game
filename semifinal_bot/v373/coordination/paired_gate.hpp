#pragma once

#include "../bot.hpp"

namespace zcy {

// Split two adjacent, destructible panels across independent reloads.
// Remember both centres across map revisions, even if the nearer panel
// breaks before the mortar comes into range.
inline void Bot::plan_gate_entry() {
    if (tick == 0 && covers.size() == 2) {
        const Rect& a = covers[0].rect;
        const Rect& b = covers[1].rect;
        if (a.w != 1 || b.w != 1 || a.y != b.y || a.h != b.h || a.h < 4 ||
            std::abs(a.x-b.x) != 1 || !segment_intersects(towers[0].pos,towers[1].pos,a) ||
            !segment_intersects(towers[0].pos,towers[1].pos,b)) return;
        Vec near{a.x+.5,a.y+.5*a.h}, far{b.x+.5,b.y+.5*b.h};
        if (distance(near,towers[side].pos)>distance(far,towers[side].pos))
            std::swap(near,far);
        paired_gate = {true,near,far};
    }
    if (!paired_gate.active) return;
    if (tick > 78 || towers[1-side].hp < 300 || allies.size() < 3 ||
        (!covers.empty() && tick > 57)) paired_gate.active = false;
}

inline const Cover* Bot::assigned_panel(const Tank& tank, Vec origin, Vec& aim) const {
    const bool heavy = tank.role == "heavy";
    const Vec centre = heavy ? paired_gate.far_panel : paired_gate.near_panel;
    for (const auto& c : covers) {
        if (!segment_intersects(centre,centre,c.rect)) continue;
        if (heavy) {
            if (!cover_aim(origin,c.rect,true,aim)) return nullptr;
        } else {
            // Both rounds have to cross the face of the same panel. A
            // shot aimed at its corner may hit the permanent wall instead.
            aim = centre;
            const double gap = distance(origin,aim);
            if (gap > 12.3 || resource_blocks(origin,aim) ||
                lane_intercepted(origin,(aim-origin).unit(),gap,1)) return nullptr;
            for (const Rect& wall : walls)
                if (!segment_intersects(centre,centre,wall) &&
                    segment_intersects(origin,aim,wall)) return nullptr;
        }
        return &c;
    }
    return nullptr;
}

inline Vec Bot::steer_gate_entry(const Tank& tank, Vec drive, bool boost) const {
    const Vec forward = paired_gate.far_panel-paired_gate.near_panel;
    const double remaining = dot(paired_gate.near_panel-tank.pos,forward);
    const bool scout=tank.role=="scout";
    const bool runner = tank.role=="assault";
    if (remaining < -2.5 || (!scout && !shots.empty() && (!runner || remaining<1.5)) ||
        incoming_mortar_targets(tank,8) ||
        plan_tower_shot(tank.pos,tank.role=="heavy",true).impact) return drive;
    for (const auto& enemy : enemies)
        if (distance(tank.pos,enemy.pos) < (scout ? 2.1 : 4.)) return drive;
    // Leave a separate centre line for the scout. Approach above or
    // below the home tower before turning into the opening.
    const double offset = runner ? -1.26 : tank.role=="heavy" ? 1.26 : 0.;
    Vec goal = paired_gate.far_panel + forward*2. + Vec{0.,offset};
    if (remaining > 7. && offset)
        goal = paired_gate.near_panel - forward*6. + Vec{0.,offset*1.77};
    if (scout) {
        // Round the tower on the inside of the assault's lane. Waiting
        // for a target to appear leaves the runner first in the doorway.
        const Vec home=towers[side].pos;
        const Vec turn=home+forward*4.32+Vec{0.,-1.44};
        if (dot(turn-tank.pos,forward)>.06) {
            goal=turn;
            if (!clear_path(tank.pos,turn)) goal=home-forward*.5+Vec{0.,-1.96};
        }
    }
    const Vec steer = (goal-tank.pos).unit();
    if (runner && !shots.empty()) {
        // An escort sees crossfire early. Check where each shot will be
        // when we arrive instead of yielding the lane to a distant ray.
        Vec pos=tank.pos;
        double heading=tank.heading;
        const double speed=next_move_speed(tank,boost);
        bool crossing=false;
        for (int i=0;i<10;++i) {
            const Vec delta=drive_step((goal-pos).unit(),heading,std::max(2.5,speed-.05625*i));
            pos=drive_position(pos,delta);
            for (const auto& shot : shots) {
                const Vec a=shot.pos+shot.dir*(i*1.2)-pos;
                const double gap=segment_distance(a,a+shot.dir*1.2);
                if (gap<.56) return drive;
                // Check the entire opening, from our lane to the
                // mortar's lane. A shot at the mortar is visible to
                // the runner but usually crosses behind it.
                const Vec at_gate=shot.pos+shot.dir*((i+.5)*1.2);
                crossing |= std::abs(at_gate.x-pos.x)<1.2 &&
                    std::abs(at_gate.y-paired_gate.near_panel.y)<1.26+.76;
            }
        }
        // A projectile on another lane says nothing about why the
        // driver turned. Preserve its approach to the threshold.
        if (!crossing) return drive;
    }
    double yaw = tank.heading;
    const Vec next = drive_position(tank.pos,drive_step(steer,yaw,next_move_speed(tank,boost)));
    if (scout && !tank.shielded && !tank.skill_ready)
        for (const Shot& shot : shots) {
            const Vec a=shot.pos-next;
            if (segment_distance(a,a+shot.dir*3.6)<.72) return drive;
        }
    for (const auto& ally : allies)
        if (tank.id != ally.id && segment_distance(tank.pos-ally.pos,
                next-ally.pos-ally.velocity)<.78) return drive;
    return steer;
}

}  // namespace zcy
