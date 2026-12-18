#pragma once

#include "../bot.hpp"

namespace zcy {

// A turn in place can cost the only opening for a double before the last
// lock. Look one move ahead for a firing point along the edge of cover.
// The runner can still stop or reverse to let an incoming round pass.
inline bool Bot::uncover_burst(const Tank& tank, Vec& direction, bool boost) const {
    const Tower& target = towers[1-side];
    const bool follow = tank.burst==1 && burst_target.enemy<0 && burst_target.until==tick+1;
    if (target.locks != 1 || target.shield || target.hp <= 91 ||
        (!follow && (!tank.skill_ready || tank.burst || tank.reload>1)) ||
        tank.hp <= 48 || distance(tank.pos,target.pos)>14.5 ||
        incoming_mortar_targets(tank,5)) return false;
    for (const Tank& foe : enemies)
        if (distance(tank.pos,foe.pos) < 2.8) return false;
    const double speed = next_move_speed(tank,boost);
    double yaw = tank.heading;
    if (plan_tower_shot(drive_position(tank.pos,drive_step(direction,yaw,speed)),false,true).impact)
        return false;
    for (double delta : {.245,-.245,0.,.48,-.48,.72,-.72}) {
        for (double sign : {1.,-1.}) {
            const Vec step = Vec{std::cos(tank.heading+delta),std::sin(tank.heading+delta)}*sign;
            double h = tank.heading;
            const Vec p = drive_position(tank.pos,drive_step(step,h,speed));
            const auto lane = plan_tower_shot(p,false,true);
            if (!lane.impact || distance(p,tank.pos)<.12 || enemy_blocks_path(tank,p)) continue;
            const Vec aim = lane.aim-p;
            if (std::abs(angle_difference(std::atan2(aim.y,aim.x),tank.turret))>PI/5) continue;
            bool free = true;
            for (const Tank& ally : allies)
                if (ally.id!=tank.id && distance(ally.pos,p)<1.1) free=false;
            for (const Shot& shot : shots) {
                const Vec r = shot.pos-p;
                // The first segment hits after our move. For the second
                // segment we can steer again before the collision test.
                if (segment_distance(r,r+shot.dir*1.2)<.455 ||
                    segment_distance(r+shot.dir*1.2,r+shot.dir*2.4)<.32) free=false;
            }
            if (free) { direction = step; return true; }
        }
    }
    return false;
}

// A returning assault often crosses a full-health mortar on its way
// back to the last tower phase. A single hit costs one reload. The
// second would consume the skill for the entire remaining race.
inline bool Bot::save_last_burst(const Tank& tank, const DuelShot& shot) const {
    const Tower& target = towers[1-side];
    // After the cross-bank duel both friendly guns can already cover
    // the second lock. A respawn shot at a distant, healthy defender
    // should not consume the next two-hit volley on the enemy tower.
    if (field_name==u8"东九·湖光" && tank.role=="assault" && tank.hp>48 &&
        target.locks<=2 && target.hp<=175 && target.hp>32 &&
        std::count_if(allies.begin(),allies.end(),[&](const Tank& a){
            return a.id!=tank.id && distance(a.pos,target.pos)<10.;
        })==2) {
        for (const auto& e:enemies)
            if (shot.target_id==e.id && e.hp>48 &&
                distance(tank.pos,e.pos)>3. && distance(tank.pos,target.pos)>13.)
                return true;
    }
    if (tank.role != "assault" || tank.hp <= 24 || target.locks > 1 ||
        target.hp <= 16 || !shot.damage || shot.target_id < 0) return false;
    // At the last shield a distant scout already leaving the lane
    // cannot stop our salvo. Keep both rounds for the opening.
    if (!target.locks && target.shield && tank.hp>48 && shot.impact>=3 &&
        plan_tower_shot(tank.pos,false,true).impact) {
        for (const auto& e:enemies)
            if (e.id==shot.target_id && e.role=="scout" &&
                distance(e.pos,tank.pos)>4. && dot(e.pos-tank.pos,e.velocity)>.15 &&
                distance(e.pos,towers[side].pos)>8.) return true;
    }
    // A teammate already has the last heavy in sight. One direct hit is
    // lethal. If it misses, the ally can finish before our next reload.
    for (const Tank& foe : enemies) {
        if (foe.id!=shot.target_id || foe.role!="heavy" || foe.hp>shot.damage ||
            foe.shielded || distance(tank.pos,foe.pos)<2.) continue;
        for (const Tank& ally : allies)
            if (ally.role=="scout" && ally.reload_known && ally.reload<=12 &&
                distance(ally.pos,foe.pos)<2.8 && clear_shot(ally.pos,foe.pos) &&
                !resource_blocks(ally.pos,foe.pos,.02)) return true;
    }
    if (target.locks) {
        // A partner is already working on the penultimate phase. Even if
        // our first direct hit is still a few corners away, a 120-tick
        // cooldown can cover the rest of the race.
        bool partner = false;
        for (const Tank& ally : allies)
            if (ally.id != tank.id && (plan_tower_shot(ally.pos,ally.role=="heavy",true).impact ||
                (ally.hp > 32 && distance(ally.pos,target.pos) < 13.85 &&
                 tick - last_tower_hit <= 15)))
                partner = true;
        if (!partner) return false;
        // On a return run the pair at the tower can open the last
        // shield before the double reloads. A moving mortar that
        // cannot be killed in two hits is not worth the second round.
        if (target.shield>=10 && tank.hp>48 && shot.impact>=3 &&
            distance(tank.pos,target.pos)<26. && allies.size()==3) {
            bool paired=true;
            for (const auto& ally:allies) {
                if (ally.id==tank.id) continue;
                if (ally.hp<=24 || distance(ally.pos,target.pos)>10.5) paired=false;
            }
            if (paired)
                for (const auto& e:enemies)
                    if (e.id==shot.target_id && e.role=="heavy" && e.hp>2*shot.damage &&
                        distance(tank.pos,e.pos)>4.) return true;
        }
        // During the long lock, a single shot reloads on the way in.
        // Reserve the double for the tower when a distant scout has
        // time to react, or a heavy will survive even two good hits.
        if (target.shield > 10) {
            constexpr int reload=15;
            const double reach=13.85+(target.shield+reload)*next_move_speed(tank,false)/10.;
            if (tank.hp<=48 || shot.impact<3 || distance(tank.pos,target.pos)>reach)
                return false;
            for (const Tank& foe : enemies) {
                if (foe.id!=shot.target_id) continue;
                if (foe.role=="scout") return distance(foe.pos,tank.pos)>=2.4;
                if (foe.role!="heavy" || foe.hp<=2*shot.damage ||
                    distance(foe.pos,tank.pos)<3.6) return false;
                // Do not abandon a teammate already finishing this heavy.
                for (const Tank& ally : allies)
                    if (ally.id!=tank.id && distance(ally.pos,foe.pos)<5. &&
                        clear_shot(ally.pos,foe.pos)) return false;
                return true;
            }
            return false;
        }
        for (const auto& foe : enemies) {
            if (foe.id!=shot.target_id || foe.role!="scout" ||
                distance(foe.pos,tank.pos)<2.4 || tank.hp<=48) continue;
            if (shot.impact>=3 || target.hp<=107 || foe.hp<=shot.damage)
                return true;
        }
        if (distance(tank.pos,target.pos)>25) return false;
    }
    for (const auto& foe : enemies) {
        if (foe.id != shot.target_id || foe.hp <= 2*shot.damage) continue;
        // Don't give up a way out of an actual blockade.
        if (stalled_ticks.count(tank.id) && stalled_ticks.at(tank.id) >= 4 &&
            distance(tank.pos,foe.pos) < 1.6) return false;
        return distance(foe.pos,tank.pos) > 2.1 || foe.role == "heavy";
    }
    return false;
}

// Compare the last lock time with and without a double. Capping damage
// at the lock means the second shot can cost three ticks on the next
// reload while buying no time at all. Keep it for the unshielded finish.
inline bool Bot::hold_for_unlock(const Tank& tank, int impact) const {
    const Tower& tower = towers[1-side];
    if (tower.locks != 1 || !impact || tower.shield > impact) return false;
    if (tank.hp <= 24) {
        // Low health only warrants cashing in the double immediately if
        // the lane is contested or an incoming hit threatens the next shot.
        if (incoming_mortar_targets(tank,12)) return false;
        for (const auto& round : shots)
            if (segment_distance(round.pos-tank.pos,round.pos+round.dir*12.-tank.pos) < 1.) return false;
        for (const auto& enemy : enemies)
            if (distance(tank.pos,enemy.pos) < 9. ||
                (distance(tank.pos,enemy.pos)<13. && clear_shot(tank.pos,enemy.pos))) return false;
    }
    constexpr int horizon = 30;
    std::array<double,horizon+1> due{};
    for (const auto& round : tower_rounds) {
        int t = round.arrival-tick;
        if (t >= std::max(1,tower.shield) && t <= horizon) due[t] += round.damage;
    }
    for (const Tank& ally : allies) {
        if (ally.id == tank.id || ally.hp <= 16 || !ally.reload_known) continue;
        const bool heavy = ally.role == "heavy";
        const int release = std::max(1,ally.reload);
        const auto shot = plan_tower_shot(ally.pos,heavy,true,release);
        if (!shot.impact) continue;
        const int t = std::max(tower.shield,release - 1 + shot.impact);
        if (t <= horizon)
            due[t] += heavy ? mortar_damage_at(distance(shot.aim,tower.pos)) : 10.;
        if (!heavy && t+15 <= horizon) due[t+15] += 10.;
    }
    auto lock_at = [&](bool burst) {
        double left = tower.hp - 75.;
        for (int t=1;t<=horizon;++t) {
            left -= due[t];
            if (t==impact || (burst && t==impact+3) || t==impact+(burst ? 18 : 15))
                left -= 16.;
            if (left <= .001) return t;
        }
        return horizon+1;
    };
    const int single = lock_at(false);
    return single <= horizon && single <= lock_at(true)+3;
}

// A passing assault on the way to our tower can be out of reach at the
// next normal reload. Check both shots against the selected vehicle ID.
inline bool Bot::finish_crossing_runner(const Tank& tank, Vec origin, const DuelShot& shot) const {
    if (tank.role != "assault" || tank.burst || !shot.impact || shot.impact > 3 ||
        shot.damage <= 0 || plan_tower_shot(origin,false,false).impact) return false;
    for (const Tank& foe : enemies) {
        if (foe.id != shot.target_id || foe.shielded || foe.role != "assault" ||
            foe.hp <= shot.damage || foe.hp > 2*shot.damage || distance(foe.pos,origin)>3.6)
            continue;
        const Vec home = towers[side].pos-foe.pos;
        if (dot(home.unit(),foe.velocity) < -.06 || resource_blocks(origin,shot.aim,.02)) return false;
        const Vec follow = foe.pos+foe.velocity*(shot.impact+3);
        return clear_shot(origin,follow) && !resource_blocks(origin,follow,.02);
    }
    return false;
}

// A burst launches its follow-up after three ticks using the current barrel
// direction. Its ordinary reload must not switch this shot back to the tower.
inline bool Bot::follow_burst_target(const Tank& tank, Vec origin, DuelShot& shot) const {
    if (tank.role != "assault" || tank.burst <= 0 || burst_target.enemy < 0 ||
        burst_target.until != tick + tank.burst) return false;
    for (const Tank& enemy : enemies) {
        if (enemy.id != burst_target.enemy) continue;
        if (enemy.shielded) return false;
        const DuelShot candidate = duel_shot(tank, origin, enemy);
        if (!candidate.impact) return false;
        shot = candidate;
        return true;
    }
    // Grass can conceal a contact target between the two shots. The second
    // round is already queued, so retain only its recent shared observation.
    // This does not start a new burst or prolong an ordinary reload duel.
    const int age = tick-burst_target.seen;
    Tank predicted = burst_target.observed;
    if (age < 1 || age > 2 || predicted.shielded || predicted.hp <= 0 ||
        distance(origin,predicted.pos) > 3.4) return false;
    const Vec step = predicted.velocity * double(age);
    for (int i=1;i<=age;++i) {
        const Vec next = burst_target.observed.pos+step*(double(i)/age);
        if (!free_point(next)) break;
        predicted.pos = next;
    }
    bool concealed = false;
    for (const Rect& patch : grass)
        if (predicted.pos.x >= patch.x && predicted.pos.x <= patch.x+patch.w &&
            predicted.pos.y >= patch.y && predicted.pos.y <= patch.y+patch.h)
            concealed = true;
    if (!concealed || !clear_shot(origin,predicted.pos) ||
        resource_blocks(origin,predicted.pos,.02)) return false;
    const DuelShot candidate = duel_shot(tank,origin,predicted);
    if (!candidate.impact || !clear_shot(origin,candidate.aim) ||
        resource_blocks(origin,candidate.aim,.02)) return false;
    shot = candidate;
    return true;
}

inline bool Bot::wait_for_double(const Tank& tank, Vec origin, const TowerShot& shot) const {
    const Tower& tower=towers[1-side];
    // A single round plus the scout's inbound hit can be one point
    // short of the last lock. Wait briefly for the double if it closes
    // this phase before either direct gun could reload.
    if (!tank.skill_ready && !tank.burst &&
        tank.skill_cooldown>0 && tank.skill_cooldown<=4 &&
        tower.locks==1 && !tower.shield && tower.hp>91. && tower.hp<=107. &&
        tank.hp>48 && !incoming_mortar_targets(tank,7) &&
        std::none_of(enemies.begin(),enemies.end(),[&](const Tank& e){
            return distance(e.pos,origin)<6.;
        })) {
        double need=tower.hp-75.;
        for (const auto& shot_in_air:tower_rounds)
            if (shot_in_air.arrival>tick &&
                shot_in_air.arrival<=tick+shot.impact+tank.skill_cooldown+3)
                need-=shot_in_air.damage;
        if (need>16. && std::all_of(allies.begin(),allies.end(),[&](const Tank& ally){
                return ally.id==tank.id || ally.reload>tank.skill_cooldown+3 ||
                    !plan_tower_shot(ally.pos,ally.role=="heavy",true).impact;
            })) return true;
    }
    return false;
}

}  // namespace zcy
