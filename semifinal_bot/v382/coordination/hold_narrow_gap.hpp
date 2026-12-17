#pragma once

#include "../bot.hpp"

namespace zcy {

// A hit on the isolated runner can reveal a column on the far road
// before all its vehicles are visible. Use the home-side passage to
// intercept at the bend rather than driving the length of an empty lane.
inline bool Bot::cross_grove(const Tank& scout, const Tank* runner,
                             Vec& goal, ScoutCover& chase) {
    if (field_name!=u8"喻家山·梧桐道" || tick<36 || tick>120 ||
        scout.hp<=48 || incoming_mortar_targets(scout,6)) return false;
    auto local=[&](Vec p) {return side ? Vec{width-p.x,height-p.y} : p;};
    const Vec here=local(scout.pos);
    const Tank* focus=nullptr;
    for (const Tank& foe:enemies) {
        const Vec p=local(foe.pos);
        if (p.y>=10.0 && foe.role!="scout" && p.x<23.5) {
            grove_until=-1;
            return false;
        }
        if (p.y<10. && foe.role!="scout" && p.x<21. &&
            (!focus || foe.role=="assault")) focus=&foe;
    }
    if (tick>grove_until) {
        if (tick>65 || !runner || runner->hp>84 || local(runner->pos).y>9. ||
            here.y<12. || here.x>16.5 || here.x<9.5) return false;
        grove_until=tick+56;
    }
    if (here.y<10.5 && focus && distance(focus->pos,scout.pos)<5.4) {
        chase={focus,focus->pos};
        return true;
    }
    constexpr Vec route[]={{12.95,7.92},{12.38,10.52},{12.3,13.33},{12.5,15.64}};
    for (Vec point:route) {
        if (point.y>=here.y-.1 || !clear_path(scout.pos,local(point))) continue;
        grove_turn=goal=local(point);
        grove_step=tick;
        if (focus) chase={focus,goal};
        return true;
    }
    return false;
}

// On Wutong's red side the wall between the scout and the upper runner
// forces a long detour. Pin a wounded mortar near its range limit while
// the rest of our team is clear of the choke.
inline ScoutCover Bot::hold_narrow_gap(const Tank& scout) {
    if (side!=0 || field_name!=u8"喻家山·梧桐道" || tick<42 || tick>170 ||
        scout.hp<=32 || allies.size()<2 || towers[1-side].locks<1) return {};
    const Tank *gun=nullptr, *runner=nullptr;
    for (const auto& foe:enemies) {
        if (foe.role=="heavy") gun=&foe;
        if (foe.role=="assault") runner=&foe;
    }
    if (!gun || gun->shielded || !clear_shot(scout.pos,gun->pos) ||
        resource_blocks(scout.pos,gun->pos,.02)) return {};
    const bool holding=tick-gap_mark_seen<=3;
    const double gap=distance(gun->pos,scout.pos);
    if (!holding) {
        if (tick>85 || tick-gap_mark_seen<20 || gun->hp>80 || scout.hp<80 ||
            !runner || runner->hp<=48 || gun->pos.x<15. || gun->pos.x>19.5 ||
            std::abs(gun->pos.y-12.)>1.15 || gap>3. ||
            scout.pos.x>=gun->pos.x || runner->pos.y>10.5 ||
            distance(scout.pos,runner->pos)<gap+1.) return {};
    } else if (gap>3.5 || tick-gap_mark_hit>24 ||
              (runner && runner->hp<=24 && distance(scout.pos,runner->pos)<2.)) return {};
    if (!clear_path(scout.pos,gun->pos)) return {};
    // Yield to either teammate joining this corridor, even mid-mark.
    for (const Tank& ally:allies) {
        if (ally.id==scout.id) continue;
        const Vec end=ally.pos+ally.velocity*4.;
        if (segment_distance(ally.pos-scout.pos,end-scout.pos)<1.25 ||
            segment_distance(scout.pos-end,gun->pos-end)<1.) return {};
    }
    if (!holding || gun->hp<gap_mark_hp) gap_mark_hit=tick;
    gap_mark_hp=gun->hp;
    gap_mark_seen=tick;
    bool exposed=incoming_mortar_targets(scout,6);
    for (const Shot& s:shots)
        if (segment_distance(s.pos-scout.pos,s.pos+s.dir*3.6-scout.pos)<.9) exposed=true;
    if (!exposed || scout.shielded) pin_tick=tick;
    return {gun,gun->pos};
}

}  // namespace zcy
