#pragma once

#include "../bot.hpp"

namespace zcy {

// After both runners drop, a low-health scout can remove our last heavy
// during one reload. Stay with it only when the next shots can save that
// firing lane. Release the mark on respawn, a shield or the final phase.
inline ScoutCover Bot::guard_last_heavy(const Tank& scout) {
    const Tower& tower = towers[1-side];
    if (tick < 96 || tick > 250 || !tower.locks || scout.hp <= 48 ||
        (relief_start >= 0 && tick-relief_start > 45)) return {};
    const Tank *heavy = nullptr, *marker = nullptr;
    for (const Tank& ally : allies) {
        if (ally.role == "assault") return {};
        if (ally.role == "heavy") heavy = &ally;
    }
    for (const Tank& other : enemies) {
        if (other.role == "assault") return {};
        if (other.role == "scout") marker = &other;
    }
    if (!heavy || !marker || marker->shielded || marker->hp > 48 ||
        heavy->hp > 48 || !plan_tower_shot(heavy->pos,true,true).impact) return {};
    const double gap = distance(marker->pos,scout.pos);
    if (gap > (relief_start < 0 ? 3.25 : 5.) ||
        distance(marker->pos,heavy->pos) > 6.) return {};
    const auto shot = plan_tower_shot(scout.pos,false,true);
    if (shot.impact && tower.shield <= shot.impact && tower.hp-75*tower.locks <= 10 &&
        scout.reload <= 2) return {};
    const int hits = int(std::ceil(marker->hp / 16.));
    const int lethal = std::max(1,marker->reload) + 15*(int(std::ceil(heavy->hp/16.))-1);
    // Count one additional reload only when the scout can reach the
    // space between the two before the first return shot.
    const Vec screen = marker->pos + (heavy->pos-marker->pos).unit()*.95;
    const bool interpose = distance(marker->pos,heavy->pos) > 2.8 &&
        scout.hp >= 64 && ((clear_path(scout.pos,screen) &&
        distance(scout.pos,screen)*4 + 2 <= marker->reload) ||
        (gap <= 3.25 && distance(heavy->pos,marker->pos) > gap+1.25 &&
         clear_shot(scout.pos,marker->pos) && marker->reload >= scout.reload));
    const int window = lethal + (interpose ? 15 : 0);
    if (std::max(1,scout.reload) + 15*(hits-1) > window + 4) return {};
    if (relief_start < 0) relief_start = tick;
    const Vec axis = (heavy->pos-marker->pos).unit();
    Vec next = marker->pos + axis*std::min(.9,distance(marker->pos,heavy->pos)*.4);
    if (!clear_path(marker->pos,next) || distance(next,heavy->pos) < .95)
        next = marker->pos;
    if (clear_path(scout.pos,next)) {
        relief_target = next;
        relief_turn = -100;
    } else if (tick-relief_turn >= 3 || distance(scout.pos,relief_target) < .3) {
        std::vector<int> gates;
        relief_target = route(scout,marker,{},gates,&next);
        relief_turn = tick;
    }
    if (segment_distance(scout.pos-heavy->pos,relief_target-heavy->pos) < .8) return {};
    if (!incoming_mortar_targets(scout,4) && shots.empty()) pin_tick = tick;
    return {marker,relief_target};
}

}  // namespace zcy
