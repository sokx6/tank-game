#pragma once

#include "../bot.hpp"

namespace zcy {

// When both direct-fire pairs meet on the far bank, the first lock
// will take three mortar rounds even with two perfect hits. Start the
// reload now if the first splash plus two full hits already suffice.
inline bool Bot::open_bridge_cycle(const Tank& heavy, Vec origin) const {
    const Tower& target=towers[1-side];
    if (field_name!=u8"东九·湖光" || tick>85 || target.hp!=300. ||
        heavy.hp<64 || std::abs(origin.y-12.)>1. ||
        distance(origin,target.pos)>11.35 || !tower_rounds.empty()) return false;
    int guards=0;
    for (const auto& foe:enemies)
        if (foe.role!="heavy" && foe.pos.y<5.95) ++guards;
    if (guards!=2) return false;
    bool contested=false;
    for (const auto& ally:allies) {
        if (ally.role=="heavy") continue;
        if (ally.pos.y>5.95 || plan_tower_shot(ally.pos,false,true).impact) return false;
        for (const auto& foe:enemies)
            if (foe.role!="heavy" && distance(foe.pos,ally.pos)<3.5) contested=true;
    }
    if (!contested) return false;
    const Vec approach=origin+(target.pos-origin).unit()*2.;
    return clear_path(origin,approach) && !enemy_blocks_path(heavy,approach);
}

// The tower only pushes vehicles at radius <= 9. A heavy can still do 32
// damage from 9.5. Direct guns can use the shield to lengthen their first
// flight, then shorten the second one during the 15-tick reload.
inline bool Bot::cycle_station(const Tank& tank, Vec& goal) const {
    const Tower& tower = towers[1-side];
    const bool heavy = tank.role == "heavy";
    const double range = distance(tank.pos, tower.pos);
    if (!tower.locks || tower.locks == 3 || range < 9.05 || range > (heavy ? 11.5 : 13.8)) return false;
    const TowerShot now = plan_tower_shot(tank.pos, heavy, true);
    if (!now.impact) return false;
    for (const auto& enemy : enemies) {
        if (enemy.role != "heavy" && distance(enemy.pos, tank.pos) < 5.5 &&
            clear_shot(enemy.pos, tank.pos)) return false;
    }
    // A lone mortar saves flight time by advancing. Anchor only if we
    // can combine its next hit with another shot.
    bool support = false;
    for (const auto& ally : allies) {
        // A scout plus a heavy cannot clear 75 in one heavy reload.
        // Keep closing in this case to land the second blast sooner.
        if ((heavy && ally.role == "scout") ||
            (tank.role == "scout" && ally.role == "heavy")) continue;
        if (ally.id != tank.id && plan_tower_shot(ally.pos, ally.role == "heavy", true).impact) {
            support = true;
            break;
        }
    }
    if (!support) return false;
    const Vec ray = (tank.pos - tower.pos).unit();
    const Vec tangent{-ray.y, ray.x};
    // During shield expiry never cross into a shorter flight before
    // launch. Otherwise an on-time impact would become an immune hit.
    bool outbound = !heavy && !tank.burst && tower.shield >= now.impact &&
                    tank.reload <= tower.shield - now.impact + 1;
    double best = 0;
    goal = tank.pos;
    for (double skew : {0., .30, -.30, .60, -.60}) {
        const Vec step = (ray * (outbound ? 1. : -1.) + tangent * skew).unit();
        const double limit = outbound ? 12.95 : 9.32;
        const double room = outbound ? limit-range : range-limit;
        if (room < .04) break;
        for (double travel = room; travel > .03; travel -= .28) {
            const Vec dest = tank.pos + step * travel;
            const double gap = distance(dest, tower.pos);
            if (gap < 9.14 || !clear_path(tank.pos, dest) || enemy_blocks_path(tank, dest))
                continue;
            const auto next = plan_tower_shot(dest, heavy, true);
            if (!next.impact) continue;
            if (!heavy && !plan_tower_shot((tank.pos+dest)*.5, false, true).impact) continue;
            const int frames = int(std::ceil(4*travel));
            if (outbound && (frames + next.impact > tower.shield ||
                tank.reload + next.impact - 1 > tower.shield)) continue;
            bool blocked = false;
            for (const auto& ally : allies) {
                if (ally.id == tank.id) continue;
                blocked |= segment_distance(tank.pos - ally.pos,
                    dest - ally.pos - ally.velocity * std::min(frames, 4)) < .85;
            }
            if (blocked) continue;
            double score = (outbound ? gap-range : range-gap) - .1*travel;
            if (outbound) score += 2*(next.impact-now.impact);
            if (score > best) { best = score; goal = dest; }
            break;
        }
    }
    // If an obstacle prevents a useful approach, let the normal pathfinder
    // find an alternative. A loaded gun can still fire from here.
    return best > 0 || outbound || range <= 9.5;
}

inline bool Bot::await_full_blast(const Tank& tank, Vec origin) {
    const Tower& tower = towers[1-side];
    const double gap = distance(origin, tower.pos);
    if (tower.locks != 3 || gap <= 9.5 || gap > 11.5 || tank.hp <= 32 ||
        stalled_ticks[tank.id] >= 3 || incoming_mortar_targets(tank, 8)) return false;
    double remaining = tower.hp - 225.;
    for (const auto& round : tower_rounds)
        if (round.arrival > tick && round.arrival <= tick + 11) remaining -= round.damage;
    const double now = mortar_damage_at(gap - 9.);
    if (remaining <= now + .01 || towers[side].hp <= 32) return false;
    // An assault burst plus a follow-up is already 48. If both direct
    // guns can fire, 2 x (16 + 10) complements a 23 point blast instead.
    bool assault = false, scout = false;
    for (const auto& ally : allies) {
        if (ally.id == tank.id || ally.hp <= 16) continue;
        if (ally.role == "assault" && distance(ally.pos, tower.pos) <= 16.8) assault = true;
        if (ally.role == "scout" && plan_tower_shot(ally.pos, false, true).impact) scout = true;
    }
    if (assault && (now >= 27 || (scout && now >= 23))) return false;
    if (tower.hp < 300 && assault && remaining <= 16 + now) return false;
    for (const auto& enemy : enemies)
        if (enemy.role != "heavy" && distance(enemy.pos, origin) < 3.8 &&
            clear_shot(enemy.pos, origin)) return false;
    if (full_blast_deadline < 0) {
        full_blast_deadline = tick + 12;
        if (blast_deadline < 0) blast_deadline = full_blast_deadline;
    }
    // Allow a small turn around a corner instead of requiring that the
    // entire approach already be a straight, obstacle-free segment.
    return full_blast_deadline - tick >= int(std::ceil((gap-9.5)/.25)) &&
           gap <= distance(tank.pos, tower.pos) + .02;
}

}  // namespace zcy
