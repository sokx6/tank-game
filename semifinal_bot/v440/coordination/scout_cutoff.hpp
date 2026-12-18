#pragma once

#include "../bot.hpp"

namespace zcy {

// Approach the junction on the side used by the opposing runner. Once
// visible, follow its motion instead of chasing a fixed point into a wall.
inline bool Bot::scout_cutoff(const Tank& scout, const Tank*& threat, const Tank*& cover,
                              Vec& waypoint, bool& phase_priority) const {
    if (scout.role != "scout" || tick > 190 || scout.hp <= 32 ||
        towers[1-side].locks == 0 || incoming_mortar_targets(scout, 6)) return false;
    const auto intercept = [&](const Vec* line, bool inside) {
        const Tank* runner = nullptr;
        for (const Tank& other : enemies)
            if (other.role == "assault" && other.hp > 0) runner = &other;
        if (runner) {
            const double gap = distance(scout.pos, runner->pos);
            const Vec home = towers[side].pos;
            if (distance(home, runner->pos) < 24 && gap <= 11.) {
                for (double t : {std::min(gap * 2., 7.), 2., 0.}) {
                    const Vec lead = runner->pos + runner->velocity * t;
                    if (!clear_path(runner->pos, lead)) continue;
                    Vec block = lead + (home - lead).unit() * (inside ? .86 : -.86);
                    if (!clear_path(lead, block) || !clear_path(scout.pos, block)) block = lead;
                    if (!clear_path(scout.pos, block)) continue;
                    threat = runner;
                    cover = nullptr;
                    waypoint = block;
                    phase_priority = false;
                    return true;
                }
            }
        }
        if (!line || tick >= 70 || towers[1-side].locks < 3) return false;
        for (int k = std::min(6, tick / 10 + 1); k >= tick / 10; --k) {
            if (!clear_path(scout.pos, line[k]) || distance(scout.pos, line[k]) < .25)
                continue;
            if (threat && distance(scout.pos, threat->pos) < 3.) return false;
            waypoint = line[k];
            phase_priority = false;
            cover = threat = nullptr;
            return true;
        }
        return false;
    };
    // Intercept from a shoulder of the runner. On a shared approach,
    // reach the pursuer before it can pin our assault against a corner.
    // Take the inside line before a runner reaches our tower.
    // Lead along its velocity and fall back to its present position
    // when a corner hides the predicted crossing.
    // The blue approach to these gates runs behind cover. Cutting
    // inside there abandons the flank before the runner can pass.
    const bool escort_gate = side && (field_name == u8"拓竹·打印工坊" ||
        field_name == u8"东九·湖光" || field_name == u8"拓竹·双闸货站" ||
        field_name == u8"喻家山·梧桐道" || field_name == u8"拓竹·线材料仓" ||
        field_name == u8"珞喻·雨夜车站");
    if (!escort_gate && tick >= 30 && tick <= 152) {
        for (const Tank& foe : enemies) {
            if (foe.role != "assault" || foe.hp <= 0) continue;
            const double gap = distance(foe.pos,scout.pos);
            if (gap > 11.) continue;
            const Vec home = (towers[side].pos-foe.pos).unit();
            const double lead = std::min(9.,gap*2.9);
            for (double dt : {lead,lead*.5,0.}) {
                const Vec cross = foe.pos + foe.velocity*dt;
                if (!clear_path(foe.pos,cross)) continue;
                Vec meet = cross + home * (gap < 1.5 ? .7 : 1.2);
                if (!clear_path(scout.pos,meet)) meet = cross;
                if (!clear_path(scout.pos,meet)) continue;
                threat = &foe;
                waypoint = meet;
                phase_priority = false;
                cover = nullptr;
                return true;
            }
        }
    }
    if (tick >= 34) {
        const bool bridge = !side && field_name == u8"云端·悬空平台";
        const bool wire = side && field_name == u8"拓竹·线材料仓";
        const bool rooftop = side && field_name == u8"光谷·屋顶花园";
        const bool screen = bridge || rooftop || wire || (tick > 55 && (
            field_name == u8"拓竹·打印工坊" || field_name == u8"东九·湖光" ||
            field_name == u8"珞喻·雨夜车站" || field_name == u8"光谷·屋顶花园"));
        if (screen) {
            for (const Tank& hunter : enemies) {
                if (hunter.role != "scout" || distance(hunter.pos, scout.pos) > 12.) continue;
                for (const Tank& mate : allies) {
                    if (mate.role != "assault" || distance(hunter.pos, mate.pos) > 6.) continue;
                    const Vec lead = hunter.pos + hunter.velocity * 4.;
                    // Step into the gap before contact. Once the cars touch,
                    // stay on the pursuer's rear quarter to free the runner.
                    const Vec pass = (mate.pos - lead).unit();
                    Vec goal = lead + pass * (distance(mate.pos, hunter.pos) > 2.4 ? .95 : -.88);
                    if (!clear_path(scout.pos, goal)) goal = hunter.pos;
                    if (!clear_path(scout.pos, goal)) continue;
                    threat = &hunter;
                    waypoint = goal;
                    phase_priority = false;
                    cover = nullptr;
                    return true;
                }
            }
            if (wire) return false;
        }
        if (screen || (side && (field_name == u8"喻家山·梧桐道" || field_name == u8"东九·湖光"))) {
            const double lead_ticks = rooftop ? 6. : 3.;
            for (const Tank& foe : enemies) {
                if (foe.role != "assault" || distance(scout.pos, foe.pos) > 12.) continue;
                const Vec lead = foe.pos + foe.velocity * lead_ticks;
                const Vec aim = (towers[side].pos-lead).unit();
                const Vec across{-aim.y, aim.x};
                Vec goal = lead + aim*.5 - across;
                if (!clear_path(scout.pos, goal)) goal = foe.pos;
                if (!clear_path(scout.pos, goal)) continue;
                threat = &foe;
                waypoint = goal;
                phase_priority = false;
                cover = nullptr;
                return true;
            }
        }
    }
    if (side == 0 && field_name == u8"东九·湖光") return intercept(nullptr, false);
    if (side == 1 && field_name == u8"东九·湖光") return intercept(nullptr, false);
    if (side == 0 && field_name == u8"云端·悬空平台") {
        constexpr Vec line[] = {{6.08,10.19},{8.71,9.22},{11.15,8.74},{12.09,7.95},{13.19,6.83},{13.44,6.94},{13.57,7.16}};
        return intercept(line, true);
    }
    if (side == 1 && field_name == u8"云端·悬空平台") {
        constexpr Vec line[] = {{29.92,10.19},{27.29,9.22},{24.85,8.74},{23.91,7.95},{22.06,6.66},{19.63,6.41},{17.55,6.46}};
        return intercept(line, true);
    }
    if (side == 0 && field_name == u8"光谷·屋顶花园") return intercept(nullptr, false);
    if (side == 1 && field_name == u8"喻园·折线草廊") return intercept(nullptr, true);
    if (side == 0 && field_name == u8"喻家山·梧桐道") return intercept(nullptr, true);
    if (side == 1 && field_name == u8"喻家山·梧桐道") return intercept(nullptr, true);
    if (side == 0 && field_name == u8"拓竹·双闸货站") {
        constexpr Vec line[] = {{6.06,10.15},{8.00,9.58},{9.89,8.89},{12.33,8.91},{14.10,10.08},{16.22,10.33},{18.71,10.44}};
        return intercept(line, true);
    }
    if (side == 1 && field_name == u8"拓竹·双闸货站") return intercept(nullptr, false);
    if (side == 1 && field_name == u8"拓竹·打印工坊") return intercept(nullptr, false);
    // The divider puts the hunter outside our direct line. Meet it on
    // the far side so the returning assault can clear the shield pulse.
    if (side == 0 && field_name == u8"拓竹·线材料仓" && tick >= 65) {
        for (const Tank& hunter : enemies) {
            if (hunter.role != "scout" || distance(scout.pos, hunter.pos) > 13.) continue;
            for (const Tank& mate : allies) {
                if (mate.role != "assault" || distance(mate.pos, hunter.pos) > 7.) continue;
                const Vec lead = hunter.pos + hunter.velocity * 5.;
                Vec point = lead + (lead - mate.pos).unit();
                if (!clear_path(scout.pos, point)) point = hunter.pos;
                if (!clear_path(scout.pos, point)) continue;
                waypoint = point;
                threat = &hunter;
                phase_priority = false;
                cover = nullptr;
                return true;
            }
        }
    }
    if (side == 1 && field_name == u8"拓竹·线材料仓") return intercept(nullptr, false);
    if (side == 0 && field_name == u8"珞喻·雨夜车站") return intercept(nullptr, false);
    if (side == 1 && field_name == u8"珞喻·雨夜车站") return intercept(nullptr, true);
    if (side == 0 && field_name == u8"青年园·月下回廊") return intercept(nullptr, true);
    return false;
}

}  // namespace zcy
