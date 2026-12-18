#pragma once

#include "../bot.hpp"

namespace zcy {

inline DuelShot Bot::duel_shot(const Tank& tank, Vec origin, const Tank& enemy) const {
    const bool heavy = tank.role == "heavy";
    if (!heavy && enemy.shielded) return {};
    Vec predicted = enemy.pos;
    int impact = 0;
    const Vec actual = enemy.pos - origin;
    // The opening sweep extends from .5 to 1.7 cells. At contact
    // the runner can reverse before impact but cannot move .42 cells
    // under ordinary drive. Aim at its present centre on a clear lane.
    const bool inside_sweep = actual.length() >= .5 && actual.length() <= 1.7;
    // Centre the first sweep of a contact burst. Keep the established
    // single-shot timing after the skill has been spent, since changing
    // that reload can also move the next tower volley.
    const bool contact_sweep = tank.role == "assault" && inside_sweep &&
        (tank.skill_ready || tank.burst == 1) &&
        (tank.reload <= 1 || tank.burst == 1) &&
        std::abs(angle_difference(std::atan2(actual.y,actual.x),tank.turret)) <= PI/5 &&
        clear_shot(origin,enemy.pos) && !resource_blocks(origin,enemy.pos,.02);
    const bool short_mark = tank.role == "scout" && enemy.role == "assault" &&
        (inside_sweep || (enemy.reversed && actual.length() <= 3.4)) && tank.reload <= 1 &&
        std::abs(angle_difference(std::atan2(actual.y,actual.x),tank.turret)) <= PI/5 &&
        clear_shot(origin,enemy.pos) && !resource_blocks(origin,enemy.pos,.02);
    for (int pass = 0; pass < 3; ++pass) {
        Vec offset = predicted - origin;
        double turn = std::abs(angle_difference(std::atan2(offset.y, offset.x), tank.turret));
        // A scheduled follow-up cannot wait for a full turret rotation.
        int launch = tank.burst > 0 ? tank.burst :
            std::max({1, tank.reload, int(std::ceil(turn / (PI / 5)))});
        double gap = offset.length();
        impact = launch + (heavy ? std::max(5, int(std::ceil(std::min(9.0, gap) / 0.9)))
                                  : std::max(0, int(std::ceil((gap - 0.92) / 1.2)) - 1));
        // Stop extrapolating at walls or the tower, and avoid long forecasts while reloading.
        // In two or three ticks a close runner can reverse across the
        // barrel. A centre shot covers both lateral directions equally.
        Vec delta = short_mark || contact_sweep ? Vec{} : enemy.velocity * std::min(impact, 12);
        // At the edge of the first sweep, an approaching runner can
        // reverse on the second tick. Aim between the two endpoints.
        if (tank.role == "assault" && enemy.role == "assault" &&
            actual.length() <= 2.8 && launch == 1 && impact == 2 &&
            dot(enemy.velocity,actual.unit()) < -.025) {
            const Vec middle = enemy.pos + enemy.velocity;
            if (clear_shot(origin,middle,.02) && !resource_blocks(origin,middle))
                delta = enemy.velocity;
        }
        predicted = enemy.pos;
        int steps = std::max(1, int(std::ceil(delta.length()/0.32)));
        for (int i = 1; i <= steps; ++i) {
            Vec next = enemy.pos + delta * (double(i) / steps);
            if (!free_point(next)) break;
            predicted = next;
        }
    }
    Vec offset = predicted - origin;
    double gap = offset.length();
    if (heavy) {
        if (gap > 11.45) return {};
        Vec aim = gap > 9 ? origin + offset * (9.0 / gap) : predicted;
        std::vector<std::pair<const Tank*, Vec>> targets;
        targets.reserve(enemies.size());
        for (const Tank& target : enemies) {
            Vec future = target.id == enemy.id
                ? predicted
                : target.pos + target.velocity * std::min(impact, 12);
            if (target.id != enemy.id) {
                const int samples = std::max(1, int(std::ceil(distance(target.pos, future) / 0.32)));
                for (int step = 1; step <= samples; ++step) {
                    Vec point = target.pos + (future - target.pos) * (double(step) / samples);
                    if (!free_point(point)) {
                        future = target.pos + (future - target.pos) * (double(step - 1) / samples);
                        break;
                    }
                }
            }
            targets.push_back({&target, future});
        }
        std::vector<Vec> candidates;
        auto add_landing = [&](Vec point) {
            Vec toward = point - origin;
            if (toward.length() >= 1.005) {
                candidates.push_back(point);
                return;
            }
            // Point-blank targets are still inside a minimum-range blast.
            const double bearing = toward.length() > 0.01
                ? std::atan2(toward.y, toward.x) : tank.turret;
            for (double turn : {0.0, PI/4, -PI/4, PI/2, -PI/2, PI}) {
                const double angle = bearing + turn;
                candidates.push_back(origin + Vec{std::cos(angle), std::sin(angle)} * 1.005);
            }
        };
        add_landing(aim);
        for (const auto& target : targets) add_landing(target.second);
        for (size_t i = 0; i < targets.size(); ++i) {
            for (size_t j = i + 1; j < targets.size(); ++j) {
                if (distance(targets[i].second, targets[j].second) <= 5.0)
                    add_landing((targets[i].second + targets[j].second) * 0.5);
            }
        }
        Vec best_aim = aim;
        double best_value = -1;
        double best_target_damage = 0;
        double best_total_damage = 0;
        for (Vec candidate : candidates) {
            double shot_gap = distance(origin, candidate);
            if (shot_gap < 1.0 || shot_gap > 9.0 + 1e-8 ||
                candidate.x < 0.4 || candidate.x >= width - 0.4 ||
                candidate.y < 0.4 || candidate.y >= height - 0.4) continue;
            double total_damage = 0;
            double target_damage = 0;
            double value = 0;
            for (const auto& target : targets) {
                double damage = mortar_damage_at(distance(candidate, target.second));
                if (damage <= 0) continue;
                total_damage += damage;
                value += damage;
                if (target.first->id == enemy.id) target_damage = damage;
                if (damage >= target.first->hp) value += 12.0;
            }
            if (value > best_value) {
                best_value = value;
                best_aim = candidate;
                best_target_damage = target_damage;
                best_total_damage = total_damage;
            }
        }
        if (best_value <= 0) return {};
        const double selected_turn = std::abs(angle_difference(
            std::atan2(best_aim.y - origin.y, best_aim.x - origin.x), tank.turret));
        const int selected_launch = std::max({
            1, tank.reload, int(std::ceil(selected_turn / (PI / 5)))
        });
        const double range = std::min(9.,distance(origin,best_aim));
        const int selected_flight = std::max(5, int(std::ceil(range / 0.9)));
        return {best_aim, best_target_damage, selected_launch + selected_flight, best_total_damage, enemy.id};
    }
    if (gap > 12.92 || !clear_shot(origin, predicted)) return {};
    Vec muzzle = origin + offset.unit() * 0.5;
    // v309：贴脸（<=2.2 格）时补给站挡在线路上也照打——炮弹会先打掉补给站（60 血，3 发），
    // 而不是让突击在站旁被敌方侦察贴住时整段一炮不发（云端·悬空平台 side1 实测 4s 零输出）。
    if (gap > 2.2 && resource_blocks(origin, predicted - offset.unit() * 0.42, 0.02)) return {};
    for (const Tank& other : enemies) {
        if (other.id == enemy.id) continue;
        double along = dot(other.pos - muzzle, offset.unit());
        if (along <= 0 || along >= gap - 0.92) continue;
        Vec screen = other.pos + other.velocity * (along / 1.2);
        if (segment_distance(muzzle - screen, predicted - screen) <= 0.42) return {};
    }
    const double damage = tank.role == "assault" ? 24.0 : 16.0;
    return {predicted, damage, impact, damage, enemy.id};
}

inline DuelShot Bot::escort_shot(const Tank& tank, Vec origin, bool supporting_siege, bool reserve_for_tower) const {
    DuelShot best;
    double best_value = 0;
    for (const Tank& enemy : enemies) {
        if (enemy.shielded || distance(origin, enemy.pos) > 10.5) continue;
        DuelShot shot = duel_shot(tank, origin, enemy);
        if (!shot.damage || shot.impact > 17) continue;
        Vec gun{std::cos(enemy.turret), std::sin(enemy.turret)};
        for (const Tank& ally : allies) {
            if (ally.id == tank.id || ally.role == "scout") continue;
            bool mortar_relief = enemy.role == "heavy" && incoming_mortar_targets(ally, 8);
            bool relief = threatens_sieger(enemy, ally) && shot.impact <= (mortar_relief ? 10 : 7) &&
                (mortar_relief || ally.hp <= 48 || (ally.role == "heavy" && ally.hp < 85 &&
                !plan_tower_shot(ally.pos, true, true).impact));
            if (reserve_for_tower && !relief) continue;
            Vec offset = ally.pos - enemy.pos;
            double along = dot(offset, gun);
            double across = std::abs(offset.x * gun.y - offset.y * gun.x);
            bool pinned = offset.length() < 2.8 &&
                (along > 0.2 || offset.length() < 1.35) &&
                clear_shot(enemy.pos, ally.pos);
            bool aimed = along > 0 && along <= (enemy.role == "heavy" ? 11.5 : 12.9) &&
                across < (enemy.role == "heavy" ? 2.5 : 1.25) &&
                (enemy.role == "heavy" || clear_shot(enemy.pos, ally.pos));
            if (!relief && !pinned && (supporting_siege || tank.role != "scout" || enemy.role == "scout" ||
                !aimed || plan_tower_shot(ally.pos, ally.role == "heavy", true).impact)) continue;
            double value = (relief ? 4.0 : pinned ? 2.0 : 1.0) * (ally.role == "heavy" ? 1.4 : 1.0) *
                (ally.hp < 65 ? 1.3 : 1.0) / (enemy.hp + 2 * shot.impact);
            if (value > best_value) { best_value = value; best = shot; }
        }
    }
    return best;
}

inline DuelShot Bot::approach_volley(const Tank& tank, Vec origin, Vec waypoint) const {
    const bool heavy = tank.role == "heavy";
    if (tank.role == "scout" || tank.burst || tank.reload > 4 || tick > 65) return {};
    const Tower& tower = towers[1 - side];
    if (tower.hp < 300) return {};
    const double gap = distance(origin, tower.pos);
    const int cycle = heavy ? 35 : 15;
    const double stride = 0.1 * std::max(tank.speed, 2.5);
    double travel = std::max(0.0, gap - (heavy ? 9.5 : 13.85));
    if (travel < cycle * stride && !heavy) {
        // A corner can block a direct gun even from within nominal tower range.
        if (plan_tower_shot(origin, false, false).impact) return {};
        const Vec route = (waypoint - origin).unit();
        for (double d = travel; d < cycle * stride; d += 0.45) {
            const Vec station = origin + route * d;
            if (!clear_path(origin, station)) break;
            if (plan_tower_shot(station, false, false).impact) return {};
        }
        // A short waypoint gives too little evidence about the far side of the turn.
        if (distance(origin, waypoint) < 1.0 || gap < 14.8) return {};
        travel = cycle * stride;
    }
    if (heavy && travel < cycle * stride) {
        // Measure the extra leg around a wall if a straight approach is impossible.
        const Vec nearest = origin + (tower.pos - origin).unit() * travel;
        if (!clear_path(origin, nearest) && clear_path(origin, waypoint)) {
            travel = distance(origin, waypoint) + std::max(0.0, distance(waypoint, tower.pos) - 9.5);
        }
    }
    const double delay = std::max(0.0, cycle - travel / stride);
    if (delay > 6.0 || (heavy && tick > 47)) return {};
    DuelShot best;
    double best_value = 0;
    for (const Tank& enemy : enemies) {
        if (enemy.shielded || enemy.role == "scout") continue;
        const DuelShot candidate = duel_shot(tank, origin, enemy);
        if (!candidate.impact || candidate.damage < 16) continue;
        const double priority = enemy.role == "assault" ? 1.25 : 1.0;
        const double value = priority * candidate.damage + 0.5 * (candidate.total_damage - candidate.damage)
            - 0.35 * candidate.impact - delay * 3.0;
        if (value > best_value) { best = candidate; best_value = value; }
    }
    // A scout about to drive into our approach can absorb the first
    // two reloads under its shield. Use the otherwise idle shot before
    // contact. Preserve the burst and the earlier tower checks above.
    if (!heavy && !best.impact && delay <= 0 && tank.reload <= 1) {
        for (const Tank& marker : enemies) {
            if (marker.role != "scout" || marker.shielded) continue;
            const Vec delta = marker.pos-origin;
            const Vec closing = marker.velocity - tank.velocity;
            if (delta.length() > 6.1 || delta.length() < 3.5 ||
                dot(closing,delta.unit()) > -.18 ||
                segment_distance(delta,delta+closing*12) > 2.05) continue;
            const DuelShot contact = duel_shot(tank,origin,marker);
            if (contact.impact && contact.impact <= 4 &&
                distance(contact.aim,marker.pos) <= 1.15 &&
                clear_shot(origin,marker.pos)) return contact;
        }
    }
    return best;
}

inline const Tank* Bot::select_enemy(const Tank& tank) const {
    const Tank* best = nullptr;
    double best_score = INF;
    for (const Tank& enemy : enemies) {
        double gap = distance(tank.pos, enemy.pos);
        bool can_shoot = tank.role == "heavy" || clear_shot(tank.pos, enemy.pos);
        double score = gap + (can_shoot ? 0.0 : 5.0);
        score -= clamp((50.0 - enemy.hp) / 20.0, 0.0, 1.0) * 1.5;
        score -= std::max(0.0, 7.0 - distance(enemy.pos, towers[side].pos)) * 0.25;
        if (score < best_score) {
            best_score = score;
            best = &enemy;
        }
    }
    return best;
}

}  // namespace zcy
