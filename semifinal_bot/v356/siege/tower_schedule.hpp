#pragma once

#include "../bot.hpp"

namespace zcy {

inline void Bot::schedule_tower_shots(picojson::array& actions) {
    if (tower_offers.empty()) return;
    const Tower& tower = towers[1-side];
    const int full = (1 << tower_offers.size()) - 1;
    int selected = full;
    // Near a lock, compare firing now with saving a loaded round for the first
    // vulnerable tick. Already airborne shots arrive even if their shooter turns away.
    if (tower.locks > 0 && tower.hp - tower.locks * 75.0 <= 58 && tower.shield < 12) {
        constexpr int horizon = 54;
        double best = -INF;
        for (int mask = full; mask >= 0; --mask) {
            std::array<double, horizon + 1> hits{};
            for (const TowerRound& round : tower_rounds) {
                int at = round.arrival - tick;
                if (at > 0 && at <= horizon) hits[at] += round.damage;
            }
            bool can_lock = false;
            double before = 0;
            for (size_t i = 0; i < tower_offers.size(); ++i) {
                if (!(mask & (1 << i))) continue;
                const TowerOffer& o = tower_offers[i];
                hits[o.arrival] += o.damage;
                if (o.burst) hits[o.arrival + 3] += o.damage;
            }
            int unlock = 0;
            for (int t = std::max(1, tower.shield); t <= 15; ++t) {
                before += hits[t];
                if (before >= tower.hp - tower.locks * 75.0 - 0.001) {
                    unlock = t + 30;
                    can_lock = true;
                    break;
                }
            }
            if (!can_lock) continue;
            for (size_t i = 0; i < tower_offers.size(); ++i) {
                const TowerOffer& o = tower_offers[i];
                bool fired = (mask & (1 << i)) != 0;
                int due = fired ? std::max(unlock, o.arrival + o.reload + (o.burst ? 3 : 0)) : unlock;
                if (due <= horizon) hits[due] += o.damage;
                if (!fired && o.burst && due+3 <= horizon) hits[due+3] += o.damage;
                due += o.reload + (!fired && o.burst ? 3 : 0);
                if (due <= horizon) hits[due] += o.damage;
            }
            double hp = tower.hp, score = 0;
            int locks = tower.locks, shield = tower.shield;
            for (int t = 1; t <= horizon; ++t) {
                if (t >= shield && hits[t] > 0) {
                    hp = std::max(0.0, hp - hits[t]);
                    if (locks && hp <= locks * 75) {
                        hp = locks * 75.0;
                        --locks;
                        shield = t + 30;
                    }
                }
                score += tower.hp - hp;
            }
            if (score > best + 0.001) { best = score; selected = mask; }
        }
    }
    for (size_t i = 0; i < tower_offers.size(); ++i) {
        const TowerOffer& o = tower_offers[i];
        if (selected & (1 << i)) {
            // Only the assault's own accepted shot closes its approach.
            // A teammate firing across the bridge does not imply a clear lane.
            for (const Tank& ally : allies)
                if (ally.id == o.tank_id && ally.role == "assault")
                    assault_started_siege = true;
            tower_rounds.push_back({tick + o.arrival, o.damage});
            if (o.burst) tower_rounds.push_back({tick + o.arrival + 3, o.damage});
        } else {
            for (Json& act : actions) if (int(number(act, "id")) == o.tank_id) {
                act.get<picojson::object>()["fire"] = Json(false);
                if (o.burst) act.get<picojson::object>()["skill"] = Json(false);
            }
        }
    }
}

}  // namespace zcy
