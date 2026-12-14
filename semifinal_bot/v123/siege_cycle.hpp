#pragma once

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
