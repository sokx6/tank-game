#pragma once

#include "../bot.hpp"

namespace zcy {

// An early penultimate volley also moves the last reload forward.
// Back out around the south end of the partition, use the longer
// flight to land on shield expiry, then return for a short flight.
inline Vec Bot::wire_flight(const Tank& heavy, Vec drive, bool boost) {
    if (side!=0 || field_name!=u8"拓竹·线材料仓" || heavy.hp<32 ||
        towers[1].locks!=1 || incoming_mortar_targets(heavy,7)) return drive;
    const auto& tower=towers[1];
    if (tick>wire_flight_until) {
        if (tower.shield<26 || heavy.reload+7>tower.shield ||
            heavy.pos.x<27.37 || heavy.pos.x>27.97 ||
            heavy.pos.y<14. || heavy.pos.y>15.32 ||
            std::none_of(allies.begin(),allies.end(),[&](const Tank& a){
                // The scout has just been pushed by the shield.
                return a.role=="scout" && distance(a.pos,tower.pos)<10.5;
            })) return drive;
        wire_flight_until=tick+62;
        wire_flight_released=false;
    }
    for (const auto& e:enemies)
        if (distance(e.pos,heavy.pos)<6.) {
            wire_flight_until=-1;
            return drive;
        }
    if (heavy.reload>28 || !tower.shield) wire_flight_released=true;
    const Vec corner{27.53,15.63};
    const Vec outer{23.7,17.48};
    const Vec inner{27.65,15.02};
    const Vec goal=wire_flight_released ? inner : outer;
    return safe_mortar_steer(heavy,clear_path(heavy.pos,goal) ? goal : corner,drive,boost);
}

// A 35-tick reload outlasts a 30-tick shield. If a direct round can
// trigger the lock in time, preserve the heavy for the following segment.
inline bool Bot::partner_can_lock(const Tank& heavy, const TowerShot& shot) const {
    const Tower& target = towers[1-side];
    if (!target.locks || target.shield || !shot.impact ||
        heavy.hp<=32 || incoming_mortar_targets(heavy,8) ||
        distance(heavy.pos,target.pos)>9.4) return false;
    double remaining = target.hp-75.*target.locks;
    for (const auto& round : tower_rounds)
        if (round.arrival>tick && round.arrival<=tick+shot.impact)
            remaining-=round.damage;
    if (remaining<=.001) return true;
    if (remaining>16.001) return false;
    for (const Tank& ally : allies) {
        if (ally.role=="heavy" || !ally.reload_known || ally.hp<=32 || ally.burst ||
            ally.reload>std::max(3,shot.impact) || remaining>(ally.role=="scout" ? 10. : 16.)+.001 ||
            incoming_mortar_targets(ally,6)) continue;
        const int release=std::max(1,ally.reload);
        const auto direct=plan_tower_shot(ally.pos,false,true,release);
        if (!direct.impact || direct.impact+release-1>shot.impact+1) continue;
        const Vec ray=direct.aim-ally.pos;
        if (std::abs(angle_difference(std::atan2(ray.y,ray.x),ally.turret))>PI/5) continue;
        bool contested=false;
        for (const auto& enemy : enemies)
            if (distance(ally.pos,enemy.pos)<5. || distance(heavy.pos,enemy.pos)<5.)
                contested=true;
        // A scout already against the tower can finish the phase even
        // with a defender at its back. Check the actual segment from the
        // muzzle to the tower rim, not the whole area around the scout.
        if (contested || release>3 || dot(ally.velocity,ray.unit())<-.05) {
            // At the tower rim a runner's shot is immediate. If the
            // runner is already pointed into the tower and needs just
            // one more tick to load, the mortar would land in a shield.
            // Reconsider next tick with the actual direct-fire offer.
            if (ally.role=="assault" && contested && release==2 &&
                direct.impact==1 && shot.impact>=5 && heavy.hp>48 &&
                distance(ally.pos,target.pos)<2.1 &&
                distance(ally.pos+ally.velocity*2.,target.pos)<2.4 &&
                std::abs(angle_difference(std::atan2(ray.y,ray.x),ally.turret))<PI/10) {
                const Vec rim=target.pos+(ally.pos-target.pos).unit()*1.35;
                const Vec start=ally.pos+ray.unit()*.5;
                if (std::none_of(enemies.begin(),enemies.end(),[&](const Tank& e) {
                    return distance(e.pos,heavy.pos)<2. ||
                           segment_distance(start-e.pos,rim-e.pos)<.66 ||
                           (e.role=="assault" && distance(e.pos,ally.pos)<4.);
                })) return true;
            }
            if (target.locks!=1 || ally.role!="scout" || direct.impact!=1 ||
                ally.hp<=48 || heavy.hp<=48 ||
                release>shot.impact || distance(ally.pos,target.pos)>2.3) continue;
            // A short recoil step may still leave the entire release
            // window in one-tick range. Check both endpoints.
            const Vec future=ally.pos+ally.velocity*release;
            if (distance(future,target.pos)>2.9 ||
                !plan_tower_shot(future,false,true,release).impact) continue;
            const Vec start=ally.pos+ray.unit()*.5;
            const Vec end=target.pos+(ally.pos-target.pos).unit()*1.35;
            bool blocked=false;
            for (const Tank& enemy : enemies) {
                const Vec p=enemy.pos+enemy.velocity*release;
                if (distance(heavy.pos,enemy.pos)<2. ||
                    segment_distance(start-enemy.pos,end-enemy.pos)<.65 ||
                    segment_distance(start-p,end-p)<.65) blocked=true;
            }
            if (blocked) continue;
            // The scout may release this frame. On the rim its shot
            // lands immediately, so a 35-tick reload has no benefit.
            return true;
        }
        // A teammate ready now must actually have proposed the shot.
        // The joint scheduler compares both offers in that case.
        if (release>1) return true;
    }
    return false;
}

// With the runner still returning, count the scout hits that can land
// before the heavy reloads. Avoid a weak first hit that leaves the tower
// waiting for a second heavy round. Bound the wait if a corner stops us.
inline bool Bot::sync_with_scout(const Tank& tank, Vec origin, const TowerShot& hit) {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.shield || tank.hp <= 32 || towers[side].hp <= 32 ||
        tower.hp <= 32 || tower.hp > 62 || incoming_mortar_targets(tank,8) ||
        stalled_ticks[tank.id] > 2) return false;
    const Tank* scout = nullptr;
    for (const Tank& ally : allies) {
        if (ally.role == "assault" && distance(ally.pos,tower.pos)<18.) return false;
        if (ally.role == "scout") scout = &ally;
    }
    if (!scout || scout->hp <= 32 || !scout->reload_known) return false;
    for (const Tank& foe : enemies)
        if (distance(foe.pos,origin)<6. || distance(foe.pos,scout->pos)<6.) return false;
    const auto direct = plan_tower_shot(scout->pos,false,true);
    if (!direct.impact) return false;
    double left = tower.hp;
    for (const auto& round : tower_rounds)
        if (round.arrival > tick) left -= round.damage;
    // A second heavy hit takes at least 35 + 5 ticks from this release.
    int due = std::max(1,scout->reload) + direct.impact - 1;
    while (due < 41 && left > 32.) { left -= 10; due += 15; }
    const double damage = mortar_damage_at(distance(hit.aim,tower.pos));
    if (left > 32. || damage >= left || distance(origin,tower.pos) >=
        distance(tank.pos,tower.pos)-.025) return false;
    if (scout_sync_deadline < 0) scout_sync_deadline = tick+10;
    return tick < scout_sync_deadline;
}

// On the last shield, start the 35-tick reload while the first hit is
// still travelling. A second hit from close range then arrives earlier.
// Stay on the current line only if it already gives full damage and
// there's room to close in before the next release.
inline bool Bot::stage_heavy_pair(const Tank& heavy) const {
    const Tower& tower = towers[1-side];
    if (tower.locks || tower.shield < 7 || tower.hp <= 32 ||
        heavy.hp <= 16 || incoming_mortar_targets(heavy,6)) return false;
    const double gap = distance(heavy.pos,tower.pos);
    if (gap <= 4.5 || gap > 9.48) return false;
    const TowerShot opening = plan_tower_shot(heavy.pos,true,true);
    const int release = tower.shield - opening.impact + 1;
    if (release < std::max(1,heavy.reload) ||
        mortar_damage_at(distance(opening.aim,tower.pos)) < 32.) return false;

    // A nearer stationary ally, a wall or a pursuing opponent can prevent
    // the second, short flight. Keep the regular movement in those cases.
    const Vec inward = (tower.pos-heavy.pos).unit();
    const Vec station = tower.pos-inward*4.45;
    if (!clear_path(heavy.pos,station)) return false;
    for (const auto& ally : allies)
        if (ally.id != heavy.id &&
            segment_distance(heavy.pos-ally.pos,station-ally.pos) < .82) return false;
    for (const auto& foe : enemies)
        if (distance(foe.pos,heavy.pos) < 5.5 && clear_shot(heavy.pos,foe.pos))
            return false;
    for (const auto& shot : shots) {
        const Vec p = shot.pos-heavy.pos;
        if (segment_distance(p,p+shot.dir*6.) < 1.4) return false;
    }
    const TowerShot follow = plan_tower_shot(station,true,false);
    return opening.impact > follow.impact;
}

}  // namespace zcy
