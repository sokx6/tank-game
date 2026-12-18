#pragma once

#include "../bot.hpp"

namespace zcy {

// A shield duel on the upper lip is not a closed gate. The two
// escorts occupy separate lanes. Cross between them while they hold
// the enemy, before the navigator commits to the long outside detour.
inline Vec Bot::take_gate_slot(const Tank& runner, Vec drive, bool boost) {
    if (side!=0 || field_name!=u8"拓竹·双闸货站" || !covers.empty() ||
        tick<54 || tick>100 || runner.pos.x<14.6 || runner.pos.x>21.4 ||
        runner.pos.y<8.75 || runner.pos.y>13.5 || runner.hp<=24)
        return drive;
    if (tick>gate_slot_until) {
        if (tick>69 || runner.pos.x>16.65 || runner.pos.y>10.7) return drive;
        bool high=false, low=false, held=false;
        for (const auto& ally:allies) {
            if (ally.role=="scout" && ally.pos.x>17.6 && ally.pos.y<11.45) high=true;
            if (ally.role=="heavy" && ally.pos.x>16.2 && ally.pos.y>13.2) low=true;
        }
        for (const auto& rival:enemies) {
            if (rival.pos.x<20.2 && rival.pos.y>11.35 && rival.pos.y<13.1) return drive;
            if (rival.role=="scout" && rival.pos.x<20. && rival.pos.y<11.1) held=true;
        }
        if (!high || !low || !held) return drive;
        gate_slot_until=tick+36;
    }
    if (incoming_mortar_targets(runner,6)) return drive;
    const Vec goal = runner.pos.x<16.68 && runner.pos.y<11.87 ?
        Vec{16.52,12.22} : Vec{21.7,12.22};
    const Vec steer=(goal-runner.pos).unit();
    double yaw=runner.heading;
    const Vec next=runner.pos+drive_step(steer,yaw,next_move_speed(runner,boost));
    if (!free_point(next,.385)) return drive;
    for (const auto* group:{&allies,&enemies})
        for (const auto& u:*group)
            if (runner.id!=u.id && segment_distance(runner.pos-u.pos,
                next-u.pos-u.velocity)<.78) return drive;
    for (const auto& shot:shots) {
        const Vec d=shot.pos-next;
        if (segment_distance(d,d+shot.dir*2.4)<.59) return drive;
    }
    return steer;
}

// A lone scout going the other way is not a reason to turn back through
// an open gate. Use the free half of the gap until the first tower ray.
inline bool Bot::scout_gate_exit(const Tank& tank, Vec& goal) {
    if (side!=0 || tick<45 || tick>101 || !covers.empty() ||
        field_name!=u8"拓竹·双闸货站" || towers[1-side].locks!=3 ||
        tank.hp<=48 || tank.pos.x<15. || tank.pos.x>23.) return false;
    const Tank* guard=nullptr;
    for (const Tank& e:enemies) {
        if (e.role=="scout") guard=&e;
        else if (std::abs(e.pos.y-12.)<4.8 && distance(tank.pos,e.pos)<8.) {
            gate_cross_until=-1;
            return false;
        }
    }
    if (tick>gate_cross_until) {
        if (!paired_gate.active || !guard || !guard->shielded ||
            guard->pos.x>20.6 || guard->pos.x<tank.pos.x ||
            std::abs(guard->pos.y-12.)>2.5 ||
            guard->velocity.x>-.08) return false;
        // Keep the assault's upper exit free when their scout is cutting
        // across that half of the opening.
        if (guard->pos.y>11.25 || tank.pos.y<11.0 || tick>61) return false;
        gate_cross_until=tick+42;
    }
    if (incoming_mortar_targets(tank,6)) return false;
    if (plan_tower_shot(tank.pos,false,true).impact) {
        goal=gate_cross_goal=tank.pos;
        gate_cross_tick=tick;
        return true;
    }
    // Stay between the two firing lanes until we clear the far panel.
    // Cutting down early steals the mortar's first full-damage shot.
    if (tank.pos.x<19.6) {
        goal=gate_cross_goal={19.8,12.12};
        gate_cross_tick=tick;
        return true;
    }
    double best=INF;
    for (const Vec point : {Vec{21.4,14.1}, Vec{22.5,14.8},
                            Vec{21.3,15.2}, Vec{20.45,14.5}, Vec{21.2,12.0}}) {
        if (point.x<tank.pos.x+.10) continue;
        if (!clear_path(tank.pos,point)) continue;
        double cost=distance(tank.pos,point)-1.1*point.x+
            (plan_tower_shot(point,false,false).impact?0.:3.);
        const Vec delta=(point-tank.pos).unit()*.25;
        for (const auto* group:{&allies,&enemies})
            for (const Tank& u:*group) {
                if (u.id==tank.id) continue;
                const Vec rel=tank.pos-u.pos;
                const double gap=segment_distance(rel,rel+(delta-u.velocity)*6.);
                cost+=6.*std::max(0.,.95-gap);
            }
        if (cost<best) { best=cost; goal=point; }
    }
    if (best==INF) return false;
    gate_cross_tick=tick;
    gate_cross_goal=goal;
    return true;
}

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
