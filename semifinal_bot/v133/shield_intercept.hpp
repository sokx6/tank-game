#pragma once

// Direct rounds fly at most 10 frames. The latest shot that still allows
// a full reload before a range-limit prefire is 25 ticks before unlock.
inline DuelShot Bot::shield_intercept(const Tank& tank, Vec origin) const {
    const auto& tower = towers[1-side];
    const int cycle = 15, flight = 10;
    if (tower.shield < cycle + flight) return {};
    double best = 0;
    DuelShot intercept;
    for (const auto& enemy : enemies) {
        if (enemy.role == "heavy" || enemy.shielded || distance(origin, enemy.pos) > 4)
            continue;
        const auto shot = duel_shot(tank, origin, enemy);
        if (!shot.impact || shot.damage <= 0 || distance(origin,shot.aim) > 3.5) continue;
        const Vec delta = shot.aim-origin;
        const int turn = int(std::ceil(std::abs(angle_difference(
            std::atan2(delta.y,delta.x),tank.turret))/(PI/5)));
        const int ready = std::max({turn, tank.reload, 1});
        if (tower.shield < ready-1+cycle+flight) continue;
        const Vec toward = (origin-enemy.pos).unit();
        const double approach = dot(enemy.velocity-tank.velocity,toward);
        const double score = (enemy.hp <= shot.damage ? 12 : 0)
            + (enemy.role == "scout" ? 4 : 2) + approach * 2 + (4 - delta.length());
        if (score > best) { best = score; intercept = shot; }
    }
    return intercept;
}
