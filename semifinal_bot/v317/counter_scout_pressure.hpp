#pragma once

// A visible enemy scout can remove an assault or heavy during a close fight.
// Intercept it before optional lane changes and ordinary siege pursuit divert
// our scout, while leaving a finishing tower shot untouched.
inline ScoutCover Bot::counter_scout_pressure(const Tank& scout) {
    if (scout.hp <= 24 && !scout.shielded && !scout.skill_ready) return {};

    const Tower& tower = towers[1-side];
    const TowerShot tower_shot = plan_tower_shot(scout.pos, false, true);
    if (tower.locks == 0 && tower_shot.impact) return {};
    if (tower.hp - tower.locks*75. <= 10. && tower_shot.impact &&
        scout.reload <= 1 && tower.shield <= tower_shot.impact) return {};

    ScoutCover best;
    double best_value = 0.25;
    for (const Tank& enemy : enemies) {
        if (enemy.role != "scout" || enemy.shielded) continue;

        for (const Tank& ally : allies) {
            if (ally.role != "assault" && ally.role != "heavy") continue;
            const Vec toward_ally = ally.pos - enemy.pos;
            const double gap = toward_ally.length();
            if (gap > 4.8 || !clear_shot(enemy.pos, ally.pos)) continue;

            const double aim_error = std::abs(angle_difference(
                std::atan2(toward_ally.y, toward_ally.x), enemy.turret));
            const double closing = dot(enemy.velocity - ally.velocity, toward_ally.unit());
            if (gap > 2.4 && aim_error > PI/3 && closing < 0.08) continue;

            const double scout_gap = distance(scout.pos, enemy.pos);
            if (scout_gap > 13.5) continue;
            const double hostile_cycle = enemy.reload_known ? std::max(1, enemy.reload) : 15;
            const double hostile_damage = 16.;
            const double survival = hostile_cycle + 15.*std::max(
                0., std::ceil(ally.hp/hostile_damage)-1.);
            const double approach = std::max(0., scout_gap-4.2)*10./scout.speed;
            if (approach > 55.) continue;

            Vec predicted = enemy.pos + enemy.velocity*std::min(3., approach*.2);
            if (!clear_path(enemy.pos, predicted)) predicted = enemy.pos;
            const Vec ally_future = ally.pos + ally.velocity*std::min(5., approach*.2);
            Vec toward_scout = (scout.pos-predicted).unit();
            if (toward_scout.length() < .5) toward_scout = (tower.pos-predicted).unit();
            const Vec lateral{-toward_scout.y, toward_scout.x};

            for (double radius : {2.6, 3.6, 4.8}) {
                for (double turn : {0., .55, -.55, 1.1, -1.1, 1.8, -1.8, PI}) {
                    const Vec radial{toward_scout.x*std::cos(turn)-lateral.x*std::sin(turn),
                                     toward_scout.y*std::cos(turn)-lateral.y*std::sin(turn)};
                    const Vec point = predicted + radial*radius;
                    const double range = distance(point, predicted);
                    if (distance(point, ally_future) < 1.15 ||
                        !clear_path(scout.pos, point) || !clear_shot(point, predicted) ||
                        resource_blocks(point, predicted, .05)) continue;

                    const double travel = distance(scout.pos, point)*10./scout.speed;
                    const Vec aim = predicted-point;
                    const double rotation = std::ceil(std::abs(angle_difference(
                        std::atan2(aim.y, aim.x), scout.turret))/(PI/5));
                    const double flight = std::ceil(std::max(0., range-.92)/1.2);
                    const double first_hit = std::max({travel, double(scout.reload), rotation})+flight;
                    // Do not abandon a live tower lane for a countershot that
                    // arrives after the threatened ally is likely destroyed.
                    if (first_hit > survival+3.) continue;

                    const bool screens = gap > 2.2 && segment_distance(
                        point-enemy.pos, ally.pos-enemy.pos) < 1.1;
                    double value = (4.8-gap)*3.3 + (100.-ally.hp)*.08
                        + (aim_error < PI/3 ? 3. : 0.) + (closing > .08 ? 1.5 : 0.)
                        - .14*travel - .035*first_hit - .45*std::abs(range-3.5)
                        - .6*tank_incoming_risk(enemy, point, int(travel)+1);
                    if (screens) value += 1.25;
                    if (scout.hp < 64 && !scout.shielded && !scout.skill_ready) value -= 3.5;
                    if (value > best_value) {
                        best_value = value;
                        best = {&enemy, point};
                    }
                }
            }
        }
    }
    return best;
}
