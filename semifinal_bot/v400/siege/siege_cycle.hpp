#pragma once

#include "../bot.hpp"

namespace zcy {

// A close mark is useful while the runner is firing. When contact is lost
// let the existing grass recovery run first, then spend the respawn window
// on the tower. A new, immediate threat to home can cancel the crossing.
inline bool Bot::release_scout(const Tank& scout) {
    const Tower& tower = towers[1-side];
    const Tower& home = towers[side];
    bool urgent = false, contact = false;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "scout" || enemy.shielded) continue;
        const double gap = distance(enemy.pos, scout.pos);
        const double reach = distance(enemy.pos, home.pos);
        const bool exposed = clear_shot(scout.pos, enemy.pos);
        if (enemy.role == "assault") {
            runner_seen = tick;
            if (gap < 3.2 && exposed) runner_close = tick;
            contact = gap < 4 && reach < 18 && exposed;
            urgent |= contact && (reach <= 13.85 || enemy.hp <= 32);
        } else if (exposed && gap <= 3 && reach < 11.5 &&
                   (enemy.hp <= 32 || (home.hp <= 32 && enemy.reload <= 6))) {
            urgent = true;
        }
    }
    // When both direct lanes are already open, two volleys plus a single
    // heavy hit can complete all 75 HP. Preserve the pair instead of sending
    // one of the two guns after a full-health opponent across the map.
    if (tick >= 56 && !urgent && plan_tower_shot(scout.pos, false, true).impact) {
        for (const Tank& ally : allies) {
            if (ally.role != "assault" || !plan_tower_shot(ally.pos, false, true).impact) continue;
            pair_until = tick + 12;
            return true;
        }
    }
    // The other gun may be ready one corner before our scout. Arrive
    // during its reload, even when a healthy heavy is visible farther back.
    if (tick >= 65 && !urgent && !contact && distance(scout.pos, tower.pos) < 17.) {
        for (const Tank& ally : allies) {
            if (ally.role != "assault" || !plan_tower_shot(ally.pos, false, true).impact) continue;
            Vec lane;
            double eta = INF;
            if (nearby_firing_lane(scout, lane, &eta) && eta <= 24.) {
                counter_until = tick + 18;
                return true;
            }
        }
    }
    if (tick < 85) return false;
    const TowerShot shot = plan_tower_shot(scout.pos, false, true);
    if (shot.impact && !tower.locks && tower.hp <= 10.0) return true;
    if (urgent) { counter_until = -1; return false; }
    // Do not restart this timer every frame after a single disappearance.
    if (runner_seen >= runner_close && runner_seen - runner_close <= 22 &&
        tick - runner_seen == 17 && runner_close >= 0)
        counter_until = tick + 62;
    if (tick < counter_until) return true;
    if (contact) return false;
    if (tower.locks <= 1 && (shot.impact || distance(scout.pos, tower.pos) < 16))
        return true;
    return tick >= 115 && tick - runner_seen > 20 && (shot.impact || tower.locks < 3);
}

// Keep an open firing corridor during reload. Instead of pricing the push
// as an absolute ban on moving inside nine cells, check whether the vehicle
// can shoot again when the shield expires. A wall can stop the push early.
inline bool Bot::press_siege(const Tank& tank, Vec& goal, bool supporting) {
    const Tower& tower = towers[1-side];
    const bool heavy = tank.role == "heavy";
    if (tank.role == "scout" && !supporting) return false;
    const TowerShot now = plan_tower_shot(tank.pos, heavy, true);
    if (!now.impact) return false;
    const double range = distance(tank.pos, tower.pos);
    // Two unobstructed lanes outside the pulse allow pre-firing at the
    // shield expiry. Do not step out of the lane to chase a shorter flight.
    if (!heavy && tick <= pair_until && tower.locks && range > 9.3 && range < 13.25 && tower.shield) {
        bool exposed = false;
        for (const auto& e : enemies)
            if (e.role != "heavy" && distance(e.pos, tank.pos) < 5 &&
                clear_shot(e.pos, tank.pos)) exposed = true;
        if (!exposed) { goal = tank.pos; return true; }
    }
    // A last shield gives both direct guns free travel time. Shoot from
    // the current outer lane on its earliest legal frame, then close during
    // reload. Overwriting this staging move can lose the final shot by one tick.
    if (!heavy && !tower.locks && tower.shield && !tank.burst &&
        tank.reload <= tower.shield && tower.shield >= now.impact) {
        bool contested = false;
        for (const Tank& e : enemies)
            contested |= distance(e.pos, tank.pos) < 4. && clear_shot(e.pos, tank.pos);
        if (!contested) {
            if (!stage_direct_volley(tank, goal)) goal = tank.pos;
            return true;
        }
    }
    const int ready = tank.burst ? tank.burst : std::max(1, tank.reload);
    // Releasing a distant shot at the unlock tick buys extra reload time.
    if (tower.shield >= now.impact && tower.shield <= now.impact + 2 &&
        ready <= 2) { goal = tank.pos; return true; }
    const double stop = heavy ? 4.45 : tank.role == "scout" ? 3.0 : 1.83;
    const Vec forward = (tower.pos - tank.pos).unit();
    const Vec across{-forward.y, forward.x};
    const double remaining = tower.hp - tower.locks * 75.0;
    const bool near_lock = tower.locks && !tower.shield && remaining <= 48;
    double best = 0;
    Vec aim = tank.pos;
    bool hunted = false;
    for (const auto& e : enemies)
        if (e.role != "heavy" && distance(e.pos, tank.pos) < 5.5 &&
            clear_shot(e.pos, tank.pos)) hunted = true;
    for (double turn : {0., .45, -.45, .9, -.9, 1.25, -1.25, 1.57, -1.57}) {
        const Vec unit = forward * std::cos(turn) + across * std::sin(turn);
        for (double stride : {4.0, 2.0, 1.0, .5}) {
            const double length = turn == 0 ? std::min(stride, range - stop) : stride;
            if (length < .12) continue;
            const Vec p = tank.pos + unit * length;
            const double next = distance(p, tower.pos);
            if (next < 1.77 || next > range + (hunted ? 1.0 : 0.0) ||
                !clear_path(tank.pos, p) || enemy_blocks_path(tank, p)) continue;
            const TowerShot future = plan_tower_shot(p, heavy, false);
            if (!future.impact) continue;
            const Vec midway = tank.pos + unit * (.5 * length);
            if (!heavy && !plan_tower_shot(midway, false, false).impact) continue;
            double gain = std::max(range, stop) - std::max(next, stop);
            if (heavy) gain += 2.0 * (std::max(0., range - 9.5) - std::max(0., next - 9.5));
            if (near_lock && next <= 9.0) {
                const Vec pushed = after_tower_pulse(p);
                if (!plan_tower_shot(pushed, heavy, false).impact &&
                    distance(p, pushed) * 4 + future.impact > 29) continue;
            }
            for (const Tank& ally : allies) {
                if (ally.id == tank.id) continue;
                if (segment_distance(tank.pos - ally.pos, p - ally.pos) < .79) gain -= 5;
            }
            if (hunted) {
                for (const Tank& e : enemies) {
                    if (e.role == "heavy" || distance(e.pos, tank.pos) > 6) continue;
                    const Vec marker = e.pos + e.velocity * 4;
                    gain += std::min(4., distance(marker, p)) - std::min(4., distance(marker, tank.pos));
                    if (!clear_shot(e.pos, p) && !clear_shot(marker, p)) gain += 4;
                }
            }
            if (gain > best) { best = gain; aim = p; }
        }
    }
    if (best <= 0 && hunted) return false;
    goal = aim;
    return true;
}

// A splash at 11.5 cells only deals 16. A runner's first double and one
// reload contribute 48. When the next few moves turn this into a full phase,
// trade a few ticks of travel for an entire reload. Do not reset the timeout
// when traffic blocks the heavy, or wait through a lethal incoming shot.
inline bool Bot::improve_first_blast(const Tank& tank, Vec origin, Vec direction,
                                     const TowerShot& shot) {
    const Tower& tower = towers[1-side];
    if (tower.locks != 3 || tick > 140 || !shot.impact || tank.hp <= 32 ||
        distance(origin, tank.pos) < .08 || stalled_ticks[tank.id] >= 2) return false;
    const double damage = mortar_damage_at(distance(shot.aim, tower.pos));
    if (damage >= 31.95) return false;
    double needed = tower.hp - 225.;
    for (const TowerRound& f : tower_rounds)
        if (f.arrival > tick && f.arrival <= tick + shot.impact) needed -= f.damage;
    if (needed <= damage + .01) return false;
    // At the far rim a 16-point opener plus a second full blast,
    // one runner and one scout shot only totals 74. If one clear step
    // reaches 17, take it even while passing a shielded marker.
    if (paired_gate.active && tick<100 && needed>=74.99 &&
        damage<17. && tank.hp>48 && !incoming_mortar_targets(tank,5) &&
        std::none_of(enemies.begin(),enemies.end(),[&](const Tank& e){
            return e.role=="assault" && distance(origin,e.pos)<4.;
        })) {
        double yaw=tank.heading;
        drive_step(direction,yaw,next_move_speed(tank,false));
        const Vec next=origin+drive_step(direction,yaw,tank.speed);
        if (free_point(next,.385) && !enemy_blocks_path(tank,next) &&
            mortar_damage_at(distance(next,tower.pos)-9.)>=17.05)
            return true;
    }
    int rounds = 0;
    for (const Tank& ally : allies) {
        if (ally.role != "assault" || ally.hp <= 16) continue;
        const double gap = distance(ally.pos, tower.pos);
        if (gap > 17.5) continue;
        const bool firing = plan_tower_shot(ally.pos, false, true).impact > 0;
        rounds = firing || gap <= 16.8 ? 3 : 2;
    }
    // Without a runner, the second full splash plus one scout hit is
    // still one point short of 75. Keep full damage when there is no
    // threat or obstacle, especially on the first traverse into range.
    if (!rounds && !clear_path(origin, origin + (tower.pos-origin).unit() *
                                       std::max(0., distance(origin,tower.pos)-9.5))) return false;
    // Choose the cheapest damage threshold that saves a runner reload.
    double required = 32;
    for (int n = 0; n <= rounds; ++n) {
        const double residual = needed - 16*n;
        if (residual <= 32 && residual > 0) {
            if (damage >= residual) return false;
            required = residual;
            break;
        }
    }
    if (blast_deadline < 0) blast_deadline = tick + 9;
    const int left = blast_deadline - tick;
    if (left <= 0 || direction.length() < .45) return false;
    if (left > 0 && damage < 27 && tank.hp >= 64 && shots.empty() &&
        distance(origin,tower.pos) < distance(tank.pos,tower.pos)-.04 &&
        !std::any_of(enemies.begin(), enemies.end(), [&](const Tank& e) {
            return e.role != "heavy" && distance(e.pos,origin) < 3.5;
        })) return true;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "heavy" || !clear_shot(enemy.pos, origin)) continue;
        const double gap = distance(origin, enemy.pos);
        const bool threatened = tank.hp <= (enemy.role == "assault" ? 48 : 32);
        if (gap < 1.2 || (gap < 2.2 && (threatened ||
            distance(tank.pos, enemy.pos) > gap))) return false;
    }
    // We may be steering around a corner now rather than driving at the
    // tower. Re-evaluate after the turn if a straight finish is still open.
    const double shortage = (required - damage) / 8. + .03;
    const Vec finish = origin + (tower.pos - origin).unit() * shortage;
    if (shortage <= left * .25 &&
        distance(tank.pos, tower.pos) - distance(origin, tower.pos) >= .1 &&
        clear_path(origin, finish) && !enemy_blocks_path(tank, finish))
        return true;
    Vec p = origin;
    double heading = tank.heading;
    drive_step(direction, heading, tank.speed);
    for (int i = 1; i <= left; ++i) {
        const Vec delta = drive_step(direction, heading, 2.5);
        Vec q = drive_position(p, delta);
        if (distance(q, tower.pos) >= distance(p, tower.pos) - .03 || enemy_blocks_path(tank, q)) break;
        const TowerShot later = plan_tower_shot(q, true, false);
        if (!later.impact) break;
        if (mortar_damage_at(distance(later.aim, tower.pos)) >= required + .02 ||
            distance(q, tower.pos) <= 9.5) return true;
        p = q;
    }
    return false;
}

}  // namespace zcy
