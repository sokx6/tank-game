#pragma once

// A heavy under pressure can turn a corner just as the scout reloads.
// Complete an effective mark only while it threatens the home tower.
inline ScoutCover Bot::finish_heavy(const Tank& scout) {
    const Tower& target = towers[1-side];
    if (target.locks < 2 || scout.hp <= 48 || tick > 215 ||
        plan_tower_shot(scout.pos, false, true).impact) return {};
    const Tank* heavy = nullptr;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "assault" && !enemy.shielded &&
            distance(enemy.pos, scout.pos) <= 5.) return {};
        if (enemy.role == "heavy") heavy = &enemy;
    }
    if (!heavy || heavy->shielded || distance(heavy->pos, towers[side].pos) > 13.5)
        return {};
    const double gap = distance(scout.pos, heavy->pos);
    if (gap < 2.6 && clear_shot(scout.pos, heavy->pos)) {
        // A bend through grass can conceal the hit until the next visible
        // sample. Require the same close target within one reload.
        if (tick - heavy_contact <= 15 && heavy->hp < heavy_contact_hp)
            heavy_damage_tick = tick;
        heavy_contact = tick;
        heavy_contact_hp = heavy->hp;
    }
    if (tick - heavy_damage_tick > 19 || gap > 5 || heavy->hp > 48) return {};
    const int hit_count = int(std::ceil(heavy->hp / 16.));
    const int finish = std::max(scout.reload, int(std::ceil(std::max(0.,gap-1.6) * 4)))
        + (hit_count-1)*15;
    if (finish >= estimated_time(side)*10) return {};
    // If the scout can contribute a volley sooner, keep our attack.
    Vec lane;
    double due = INF;
    if (nearby_firing_lane(scout, lane, &due) && due <= finish) return {};
    Vec contact = heavy->pos + heavy->velocity * std::min(5., gap * 3.);
    if (!clear_path(heavy->pos, contact)) contact = heavy->pos;
    Vec goal = contact + (scout.pos - contact).unit() * 1.05;
    if (!clear_path(scout.pos, goal) || !clear_shot(goal, contact)) {
        std::vector<int> gates;
        goal = route(scout, heavy, {}, gates, &contact);
        if (distance(scout.pos, goal) < .1) return {};
    }
    return {heavy, goal};
}
