#pragma once

#include "../bot.hpp"

namespace zcy {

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
