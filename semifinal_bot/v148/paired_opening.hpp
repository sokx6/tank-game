#pragma once

// Use the scout's vision on the approach. Both vehicles independently
// choose the same exposed attacker, even before the scout reaches contact.
inline DuelShot Bot::paired_opening(const Tank& tank, Vec origin) const {
    if (tank.role == "assault" || tick > 55 || tank.reload > 4 ||
        towers[1-side].hp < 300) return {};
    const Tank *scout = nullptr, *heavy = nullptr;
    for (const Tank& t : allies) {
        if (t.role == "scout") scout = &t;
        if (t.role == "heavy") heavy = &t;
    }
    if (!scout || !heavy || distance(scout->pos, heavy->pos) > 10.5) return {};
    const bool mortar = tank.role == "heavy";
    const Vec tower = towers[1-side].pos;
    // Do not reset a partly completed reload. Never spend the next tower
    // shot if we can already reach its full damage station within the cycle.
    if (mortar && distance(origin, tower) < 9.5 + 35 * .25) return {};
    if (!mortar && (heavy->reload > 4 || distance(origin, tower) < 13.85 + 15 * .25)) return {};
    DuelShot chosen;
    double best = 0;
    for (const Tank& foe : enemies) {
        if (foe.role == "scout" || foe.shielded ||
            distance(foe.pos, scout->pos) > 12 || !clear_shot(scout->pos, foe.pos)) continue;
        const DuelShot direct = duel_shot(*scout, mortar ? scout->pos : origin, foe);
        if (!direct.damage || direct.impact > 16) continue;
        const Vec launch = mortar ? origin : heavy->pos;
        // A newly spotted tank has no velocity yet. Recheck the angle next
        // tick instead of firing at the very edge of the blast.
        const DuelShot blast = duel_shot(*heavy, launch, foe);
        if (blast.damage < 22 || blast.impact > 15) continue;
        const double score = std::min(foe.hp, blast.damage + direct.damage)
            + (foe.role == "assault" ? 9 : 0)
            + .5 * (blast.total_damage - blast.damage) - std::abs(blast.impact - direct.impact);
        if (score > best) {
            chosen = mortar ? blast : direct;
            best = score;
        }
    }
    return chosen;
}
