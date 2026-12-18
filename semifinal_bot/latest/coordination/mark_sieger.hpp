#pragma once

#include "../bot.hpp"

namespace zcy {

inline void Bot::mark_sieger(const Tank& tank, const Tank*& threat, const Tank*& cover_target,
                             Vec& waypoint, bool& phase_priority) const {
    // An unopposed runner or mortar can keep firing for an entire phase.
    // Stay on its shoulder between shots and hand back once it leaves range.
    if (tank.role == "scout" && tick >= 32 && tank.hp > 20 &&
        towers[1-side].hp > 45 && !incoming_mortar_targets(tank, 6)) {
        const bool grove = field_name == u8"喻家山·梧桐道";
        const bool lake = field_name == u8"东九·湖光";
        const bool gate = field_name == u8"拓竹·双闸货站";
        const bool station = field_name == u8"珞喻·雨夜车站";
        const bool warehouse = field_name == u8"拓竹·线材料仓";
        const bool grass = field_name == u8"喻园·折线草廊";
        const bool wide = (!side && grove) || lake || (gate && side) ||
            (!side && warehouse) || field_name == u8"云端·悬空平台" ||
            field_name == u8"拓竹·打印工坊" || (!side && field_name == u8"青年园·月下回廊");
        const bool inside = (side && grove) || (lake && !side) || gate ||
            (warehouse && side) || grass;
        const bool prefer_mortar = (side && grove) || gate || station;
        const Tank* mark = nullptr;
        Vec intercept;
        double best = INF;
        if ((wide || inside || prefer_mortar) && (!threat || threat->role == "scout")) {
            for (const Tank& foe : enemies) {
                if (foe.hp <= 0 || foe.role == "scout") continue;
                const double gap = distance(tank.pos, foe.pos);
                if (gap > (wide ? 10. : 6.5)) continue;
                const Vec home = towers[side].pos;
                if (distance(foe.pos, home) > 21.) continue;
                Vec lead = foe.pos + foe.velocity * std::min(4., gap * 1.45);
                if (!clear_path(foe.pos, lead)) lead = foe.pos;
                Vec point = lead + (home - lead).unit() * (inside ? .95 : -.85);
                if (!clear_path(tank.pos, point)) point = foe.pos;
                if (!clear_path(tank.pos, point)) continue;
                const double cost = gap + foe.hp * .012 +
                    (foe.role == "heavy" ? (prefer_mortar ? -2. : 3.) : 0.);
                if (cost >= best) continue;
                best = cost;
                mark = &foe;
                intercept = point;
            }
        }
        if (mark) {
            threat = mark;
            cover_target = nullptr;
            phase_priority = false;
            waypoint = intercept;
        }
    }
}

// Move to the crossing before the scout can lock the runner against a wall.
// On narrow approaches keep the mortar route free for the opening shot.
inline void Bot::cover_marked_ally(const Tank& tank, const Tank*& threat, const Tank*& cover_target,
                                   Vec& waypoint, bool& phase_priority) const {
    if (tank.role == "scout" && tick > 28 && tank.hp > 24 &&
        towers[1-side].hp > 45 && !incoming_mortar_targets(tank, 6)) {
        const bool grove = field_name == u8"喻家山·梧桐道";
        const bool lake = field_name == u8"东九·湖光";
        const bool station = field_name == u8"珞喻·雨夜车站";
        const bool cross = side && (field_name == u8"云端·悬空平台" ||
            field_name == u8"拓竹·线材料仓" || field_name == u8"青年园·月下回廊");
        const bool runner_only = (grove && !side) || (lake && side);
        const bool close_cover = cross || (station && !side);
        if (grove || cross || (side && (lake || field_name == u8"拓竹·打印工坊" ||
            field_name == u8"喻园·折线草廊")) || (station && !side)) {
            for (const Tank& hunter : enemies) {
                if (hunter.role != "scout" || hunter.hp <= 0) continue;
                const double gap = distance(tank.pos, hunter.pos);
                if (gap > (runner_only ? 8. : 12.)) continue;
                for (const Tank& mate : allies) {
                    if (mate.role == "scout" || mate.hp <= 0 ||
                        (runner_only && mate.role == "heavy")) continue;
                    const Vec lead = hunter.pos + hunter.velocity * 4.;
                    const Vec partner = mate.pos + mate.velocity * 4.;
                    if (std::min(distance(lead, partner), distance(hunter.pos, mate.pos)) > 4.5)
                        continue;
                    Vec point = lead + (partner-lead).unit() * (close_cover ? .88 : -.88);
                    if (!clear_path(tank.pos, point)) point = hunter.pos;
                    if (!clear_path(tank.pos, point)) continue;
                    threat = &hunter;
                    cover_target = nullptr;
                    phase_priority = false;
                    waypoint = point;
                    break;
                }
            }
        }
    }
}

}  // namespace zcy
