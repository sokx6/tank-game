#pragma once

#include "../bot.hpp"

namespace zcy {

// A fresh runner leaving us at equal speed cannot be pinned from behind.
// Keep the second shooter on the tower while our own runner is returning.
inline bool Bot::keep_siege_lane(const Tank& scout, const Tank* runner, Vec& lane) {
    const Tower& target = towers[1-side];
    const bool outer = distance(scout.pos,target.pos)>10.;
    if (target.locks != 1 || scout.hp <= 32 ||
        (runner && distance(runner->pos,target.pos)<15.) ||
        incoming_mortar_targets(scout,6) || !plan_tower_shot(scout.pos,false,!outer).impact)
        return false;
    const Tank* opponent = nullptr;
    for (const auto& foe : enemies) {
        if (distance(scout.pos,foe.pos)<2.1 && (!outer || foe.role!="assault")) return false;
        if (foe.role=="assault") opponent=&foe;
    }
    // Cover the shield expiry and one full heavy reload. Once the
    // runner is past, do not break off to chase it from behind.
    if (outer && tick<outer_lane_until && outer_lane_tick==tick-1 &&
        (!opponent || (opponent->hp>32 &&
            (scout.shielded || distance(scout.pos,opponent->pos)>1.8))) &&
        (scout.shielded || std::none_of(shots.begin(),shots.end(),[&](const auto& shot) {
            return segment_distance(shot.pos-scout.pos,shot.pos+shot.dir*4.8-scout.pos)<1.;
        })) &&
        std::any_of(allies.begin(),allies.end(),[](const Tank& tank) {
            return tank.role=="heavy" && tank.hp>16;
        })) {
        outer_lane_tick=tick;
        lane = scout.pos;
        return true;
    }
    if (!opponent || opponent->hp<=48 ||
        distance(opponent->pos,towers[side].pos)<14.) return false;
    const Vec offset = opponent->pos-scout.pos;
    if (outer) {
        // A respawned runner can pass beside an outer firing lane.
        // Preserve the long shot unless our hull can actually stop it.
        const Vec home = towers[side].pos-opponent->pos;
        if (dot(opponent->velocity,home.unit())<.12 || offset.length()>6. ||
            segment_distance(offset,offset+opponent->velocity*12.)<.8 ||
            (scout.hp<=48 && !scout.shielded) || !runner) return false;
    } else if (dot(opponent->velocity,offset.unit())<.11) return false;
    for (const auto& ally : allies)
        if (ally.role=="heavy" && ally.hp>16 && plan_tower_shot(ally.pos,true,false).impact) {
            if (outer) {
                outer_lane_tick=tick;
                outer_lane_until=tick+target.shield+35;
            }
            lane = scout.pos;
            return true;
        }
    return false;
}

// When the other attacker is returning from spawn, a single scout round
// can decide whether the last shield starts this cycle or one reload later.
inline bool Bot::complete_pair_phase(const Tank& scout, const Tank* runner, Vec& lane) const {
    const Tower& goal = towers[1-side];
    if (goal.locks != 1 || goal.shield || scout.hp <= 32 || scout.reload > 8 ||
        (runner && distance(runner->pos,goal.pos) < 16.) || incoming_mortar_targets(scout,6))
        return false;
    const int ready = std::max(1,scout.reload);
    const auto direct = plan_tower_shot(scout.pos,false,true,ready);
    if (!direct.impact) return false;
    for (const auto& foe : enemies)
        if (foe.hp <= 32 && !foe.shielded && distance(scout.pos,foe.pos)<3.5 &&
            clear_shot(scout.pos,foe.pos)) return false;
    for (const auto& heavy : allies) {
        if (heavy.role != "heavy" || heavy.hp <= 16) continue;
        const auto hit = plan_tower_shot(heavy.pos,true,false);
        if (!hit.impact) continue;
        const int due = std::max(1,heavy.reload)+hit.impact-1;
        double need = goal.hp-75.-mortar_damage_at(distance(hit.aim,goal.pos));
        for (const auto& shot : tower_rounds)
            if (shot.arrival>tick && shot.arrival<=tick+due) need -= shot.damage;
        if (need <= 0 || need > 10.001 || ready+direct.impact-1 > due+2) return false;
        lane = scout.pos;
        return true;
    }
    return false;
}

// Two full heavy hits leave 11 HP. Preserve two scout hits on the last
// shield instead of spending a reload on a runner moving away from the tower.
inline bool Bot::finish_with_heavy(const Tank& scout, const Tank* runner, Vec& lane) {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.hp <= 10 || scout.hp <= 32 ||
        (runner && distance(runner->pos,tower.pos) < 16.) ||
        incoming_mortar_targets(scout,6)) return false;
    const Tank* heavy = nullptr;
    for (const auto& ally : allies)
        if (ally.role == "heavy" && ally.hp > 32 && distance(ally.pos,tower.pos) <= 9.5)
            heavy = &ally;
    if (!heavy) return false;
    const bool from_station = tower.shield && tick<=rim_until && tick-rim_tick<=15 &&
        distance(scout.pos,rim_position)<1.5;
    const bool following = tick <= siege_pair_end && tick - siege_pair_tick <= 10;
    if (!following && !from_station &&
        (!tower.shield || tower.shield > 23 || heavy->reload > tower.shield+6))
        return false;
    for (const auto& shot : shots) {
        const Vec p = shot.pos - scout.pos;
        // A stopped scout needs no allowance for its own next step.
        // Resume ordinary evasion if the actual lane intersects our hull.
        const double clearance = following && tower.hp <= 43 ? .62 : 1.1;
        if (segment_distance(p,p+shot.dir*4.8) < clearance) return false;
    }
    for (const auto& foe : enemies) {
        if (!clear_shot(scout.pos,foe.pos)) continue;
        if ((!following && distance(foe.pos,scout.pos) < 1.8) || (foe.hp <= 16 && !foe.shielded &&
            distance(foe.pos,scout.pos) < 4.)) return false;
    }
    const TowerShot current = plan_tower_shot(scout.pos,false,true);
    // A crossing defender can temporarily cover the rim. If the terrain
    // itself blocks the tower, leave all movement and target choice alone.
    const int flight = current.impact ? current.impact :
        plan_tower_shot(scout.pos,false,false).impact;
    if (!flight) return false;
    // The scout is already on a clear lane. Do not launch an escort shot
    // if the reload would push its next tower hit past shield expiry.
    if (!following) {
        const int release = std::max(1, tower.shield - flight + 1);
        if ((!from_station && release > 15) || scout.reload > release) return false;
        siege_pair_end = tick + tower.shield + 31;
    }
    lane = scout.pos;
    return true;
}

}  // namespace zcy
