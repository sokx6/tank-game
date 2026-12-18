#pragma once

// Once the scheduler has committed the direct guns, shorten the mortar
// flight only if its splash can complete this phase with those shots.
// Never count an unaccepted offer or damage absorbed by a shield.
inline void Bot::time_finishing_blast(picojson::array& actions, int selected) {
    const Tower& target = towers[1-side];
    if (target.locks == 3 || target.shield >= 11) return;
    const int first = std::max(1,target.shield);
    const double phase = target.hp - 75.*target.locks;
    if (phase <= 0) return;
    std::array<double,12> hits{};
    auto add = [&](int at,double damage) {
        if (at >= first && at < int(hits.size())) hits[at] += damage;
    };
    for (const TowerRound& r : tower_rounds) add(r.arrival - tick,r.damage);
    TowerOffer* mortar = nullptr;
    for (size_t i=0; i<tower_offers.size(); ++i) {
        if (!(selected & (1 << i))) continue;
        auto& offer = tower_offers[i];
        if (offer.reload == 35) {
            mortar = &offer;
        } else {
            add(offer.arrival,offer.damage);
            if (offer.burst) add(offer.arrival+3,offer.damage);
        }
    }
    if (!mortar || mortar->arrival <= 6) return;
    auto flight = planned_flights.find(mortar->tank_id);
    if (flight == planned_flights.end()) return;
    for (Json& action : actions) {
        if (int(number(action,"id")) != mortar->tank_id) continue;
        const double angle = number(action,"aim");
        const Vec ray{std::cos(angle),std::sin(angle)};
        const double range = number(action,"range");
        const Vec origin = flight->second.pos - ray*range;
        double need = phase;
        // A first lock pushes teammates away. Keep the full shot for
        // marginal gains until the last shield is gone.
        const int gain = target.locks ? 2 : 1;
        for (int at=first; at<=mortar->arrival-gain; ++at) {
            need -= hits[at];
            if (need <= 0) return;
            if (at < 6 || need > 32) continue;
            const double reach = .9*(at-1)-.002;
            const Vec landing = origin + ray*reach;
            const double gap = distance(landing,target.pos);
            if (mortar_damage_at(gap+.015) < need) continue;
            action.get<picojson::object>()["range"] = Json(reach);
            mortar->arrival = at;
            mortar->damage = mortar_damage_at(gap);
            flight->second = {landing, tick+at};
            return;
        }
    }
}
