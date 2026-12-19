#pragma once

inline SmokePlan Bot::defensive_smoke(const Tank& heavy, Vec origin) const {
    if (heavy.role != "heavy" || !heavy.skill_ready || heavy.reload > 1) return {};

    const Tank* assault = nullptr;
    for (const Tank& ally : allies)
        if (ally.role == "assault" && ally.hp > 0) assault = &ally;
    if (!assault) return {};

    SmokePlan best;
    for (const Tank& enemy : enemies) {
        if (enemy.role != "scout" || enemy.hp <= 0) continue;
        const Vec line = assault->pos - enemy.pos;
        const double gap = line.length();
        if (gap <= 2.5 || gap > 9.0 || !clear_shot(enemy.pos, assault->pos)) continue;

        const Vec bearing = line.unit();
        const Vec gun{std::cos(enemy.turret), std::sin(enemy.turret)};
        const double aimed = dot(gun, bearing);
        const double closing = dot(enemy.velocity - assault->velocity, bearing);
        const double risk = tank_incoming_risk(enemy, assault->pos, 10);
        if (aimed < 0.55 && closing < 0.08 && risk < 8.0) continue;

        Vec enemy_future = enemy.pos;
        Vec assault_future = assault->pos;
        for (int step = 0; step < 9; ++step) {
            const Vec next_enemy = enemy_future + enemy.velocity;
            const Vec next_assault = assault_future + assault->velocity;
            if (!free_point(next_enemy)) break;
            enemy_future = next_enemy;
            if (free_point(next_assault)) assault_future = next_assault;
        }
        const Vec point = (enemy_future + assault_future) * 0.5;
        const double range = distance(origin, point);
        if (range < 1.0 || range > 9.0 || point.x < 0.4 || point.x >= width - 0.4 ||
            point.y < 0.4 || point.y >= height - 0.4) continue;

        const double value = 2.0 * aimed + 0.8 * closing + risk / 16.0 +
            (100.0 - assault->hp) / 45.0 - 0.08 * range;
        if (value > best.value) best = {point, range, value, true};
    }
    return best;
}
