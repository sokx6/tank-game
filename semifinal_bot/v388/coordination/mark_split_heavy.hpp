#pragma once

#include "../bot.hpp"

namespace zcy {

// If the assault is already on the far flank, crossing the map can leave
// both opponents free. Meet the visible heavy on our side of the crossing.
inline ScoutCover Bot::mark_split_heavy(const Tank& scout) {
    const Tower& goal = towers[1-side];
    if (tick < 30 || tick > 175 || goal.locks < 2 || scout.hp <= 32 ||
        plan_tower_shot(scout.pos,false,true).impact) return {};
    const Tank *runner = nullptr, *heavy = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role == "assault") runner = &foe;
        if (foe.role == "heavy") heavy = &foe;
    }
    if (!heavy || heavy->shielded) return {};
    const Vec home = towers[side].pos;
    const double gap = distance(heavy->pos,scout.pos);
    const bool following = tick-split_start < 105 && tick-split_progress <= 24;
    if (following) {
        if (gap > 5 || (runner && distance(runner->pos,scout.pos) < 4)) return {};
    } else {
        if (!runner || split_start >= 0 || tick > 85 || goal.locks != 3 ||
            gap > 6.3 || distance(runner->pos,scout.pos) < 9 ||
            distance(heavy->pos,home) > 19) return {};
        const Vec axis = (goal.pos-home).unit();
        const Vec across{-axis.y,axis.x};
        const double wing = dot(scout.pos-home,across);
        if (std::abs(wing) < 3 || wing*dot(heavy->pos-home,across) <= 0 ||
            wing*dot(runner->pos-home,across) >= 0 ||
            std::abs(dot(runner->pos-scout.pos,across)) < 8 ||
            dot(heavy->pos-scout.pos,axis) < 0) return {};
    }
    Vec contact = heavy->pos;
    if (gap > 1.4) {
        const Vec next = contact + heavy->velocity * std::min(4.,(gap-1.)*4.);
        if (clear_path(contact,next) && clear_path(scout.pos,next)) contact = next;
    }
    // A void blocks driving but not sight. Stay on the short path around
    // the corner while the target is still moving away from the opening.
    if (!clear_path(scout.pos,contact)) {
        std::vector<int> gates;
        const Vec bend = route(scout,heavy,{},gates,&contact);
        if (distance(bend,scout.pos) < .08 || !clear_path(scout.pos,bend) ||
            distance(bend,scout.pos)+distance(bend,contact) > gap + 3.) return {};
        contact = bend;
    }
    for (const auto& ally : allies)
        if (ally.id!=scout.id && segment_distance(scout.pos-ally.pos,contact-ally.pos)<.8)
            return {};
    if (!following) split_start = tick;
    if (!following || heavy->hp < split_health) split_progress = tick;
    split_health = heavy->hp;
    // Maintain contact without steering away from a close stationary mark.
    // Leave the usual evasion in charge when a shot is about to cross us.
    bool danger = incoming_mortar_targets(scout,5);
    for (const auto& shot : shots)
        if (segment_distance(shot.pos-scout.pos,shot.pos+shot.dir*3.6-scout.pos)<1.)
            danger = true;
    if (!danger || scout.shielded) pin_tick = tick;
    return {heavy,contact};
}

}  // namespace zcy
