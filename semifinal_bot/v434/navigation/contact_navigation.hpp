#pragma once

#include "../bot.hpp"

namespace zcy {

inline bool Bot::pass_screen(const Tank& tank, const Tank& marker, Vec& goal) const {
    if (marker.role != "scout" || distance(marker.pos, tank.pos) > 4.8 ||
        plan_tower_shot(tank.pos, false, true).impact) return false;
    const Vec tower = towers[1-side].pos;
    const Vec forward = (tower - tank.pos).unit();
    const Vec across{-forward.y, forward.x};
    double best = INF;
    for (double yaw : {0., .45, -.45, .9, -.9, 1.35, -1.35, 1.8, -1.8}) {
        const Vec dir = forward*std::cos(yaw) + across*std::sin(yaw);
        for (double length : {1.25, 2.5, 3.75}) {
            const Vec corner = tank.pos + dir*length;
            if (!clear_path(tank.pos, corner)) continue;
            const Vec future = marker.pos + marker.velocity*std::min(5., length*4.);
            if (segment_distance(tank.pos-marker.pos, corner-future) < .76) continue;
            for (double shift : {0., 1.5, -1.5, 3., -3.}) {
                const Vec finish = corner + forward*2.2 + across*shift;
                if (!clear_path(corner, finish) || distance(finish, tower) >= distance(tank.pos,tower)) continue;
                const TowerShot first = plan_tower_shot(corner,false,true);
                const TowerShot second = plan_tower_shot(finish,false,true);
                const double cost = length + (first.impact ? .25*first.impact :
                    distance(corner,finish) + (second.impact ? .25*second.impact :
                    5.0 + std::max(0., distance(finish,tower)-13.85))) +
                    (clear_shot(future,corner) ? 2.0 : 0.) +
                    std::max(0., 2.25-distance(corner,future))*2.;
                if (cost < best) { best = cost; goal = corner; }
            }
        }
    }
    return best < INF;
}

inline bool Bot::rejoin_lane(const Tank& tank, Vec& goal) {
    if (!team_lane || tick > 135 || tank.hp <= 16 || towers[1-side].locks < 2 ||
        plan_tower_shot(tank.pos, false, true).impact) return false;
    const auto* path = team_lane->points[1];
    int& cursor = lane_cursor[1];
    const Vec tower = towers[1-side].pos;
    bool contact = false;
    for (const Tank& other : enemies)
        contact |= other.role == "scout" && distance(tank.pos, other.pos) < 5;
    if (!contact && tick > rejoin.until && distance(tank.pos, path[cursor]) < 2.0) return false;
    auto usable = [&](Vec point) {
        if (!clear_path(tank.pos, point) || distance(tank.pos, point) < .30) return false;
        for (const Tank& other : enemies) {
            const Vec before = tank.pos - other.pos;
            const Vec after = point - other.pos - other.velocity * std::min(5.,distance(tank.pos,point)*4.);
            if (segment_distance(before,after) < .755 && dot(before,after-before) < 0) return false;
        }
        return true;
    };
    if (tick <= rejoin.until && rejoin.next >= cursor && usable(rejoin.corner)) {
        goal = rejoin.corner;
        return true;
    }
    const double current = distance(tank.pos,tower);
    double best = INF;
    Rejoin plan;
    for (int j = std::min(cursor+12,32); j >= cursor; --j) {
        const Vec end = path[j];
        const double leg = distance(tank.pos,end);
        if (leg > 6.75 || leg < .6 || distance(end,tower) > current+.4) continue;
        const Vec dir = (end-tank.pos).unit();
        const Vec across{-dir.y,dir.x};
        const TowerShot lane = plan_tower_shot(end,false,true);
        for (double offset : {0., -1.1, 1.1, -2., 2.}) {
            const Vec corner = offset == 0 ? end :
                tank.pos + dir*std::min(leg*.55,1.8) + across*offset;
            if (!usable(corner) || (offset && !clear_path(corner,end))) continue;
            const double traveled = distance(tank.pos,corner) + distance(corner,end);
            const double cost = traveled + (lane.impact ? .25*lane.impact :
                3. + std::max(0., distance(end,tower)-13.0)) + .34*(32-j) +
                .45*std::max(0.,distance(corner,tower)-current);
            if (cost >= best) continue;
            best = cost;
            plan = {corner, tick+4, j};
        }
    }
    if (best >= INF) return false;
    rejoin = plan;
    goal = plan.corner;
    return true;
}

inline bool Bot::assault_escape_blocker(const Tank& tank, Vec waypoint, Vec& escape_goal) const {
    if (tank.role != "assault" || distance(tank.pos, waypoint) < 0.55 ||
        plan_tower_shot(tank.pos, false, true).impact) return false;

    const Vec toward_tower = (towers[1 - side].pos - tank.pos).unit();
    const Tank* blocker = nullptr;
    double closest = INF;
    for (const Tank& enemy : enemies) {
        const Vec offset = enemy.pos - tank.pos;
        const double ahead = dot(offset, toward_tower);
        const double across = std::abs(offset.x * toward_tower.y - offset.y * toward_tower.x);
        const double gap = offset.length();
        if (ahead <= 0.0 || ahead > 1.9 || across > 0.95 || gap > 1.9) continue;
        if (gap < closest) {
            closest = gap;
            blocker = &enemy;
        }
    }
    if (!blocker) return false;

    const Vec predicted_blocker = blocker->pos + blocker->velocity * 1.5;
    const Vec away = (tank.pos - predicted_blocker).unit();
    const Vec across{-toward_tower.y, toward_tower.x};
    const std::array<Vec, 5> directions{{
        away,
        (away + across).unit(),
        (away - across).unit(),
        (away + across * 1.6).unit(),
        (away - across * 1.6).unit()
    }};
    const Vec tower = towers[1 - side].pos;
    double best = INF;
    for (Vec direction : directions) {
        if (dot(direction, away) < 0.2) continue;
        const Vec point = tank.pos + direction * 1.55;
        if (!free_point(point, 0.42) || !clear_path(tank.pos, point) ||
            distance(point, predicted_blocker) < 1.25) continue;

        bool occupied = false;
        for (const Tank& ally : allies) {
            if (ally.id != tank.id && distance(point, ally.pos + ally.velocity * 1.5) < 1.05) {
                occupied = true;
                break;
            }
        }
        if (occupied) continue;
        for (const Tank& enemy : enemies) {
            if (enemy.id != blocker->id &&
                distance(point, enemy.pos + enemy.velocity * 1.5) < 1.05) {
                occupied = true;
                break;
            }
        }
        if (occupied) continue;

        const double progress = distance(tank.pos, tower) - distance(point, tower);
        const double clearance = distance(point, predicted_blocker);
        const double cost = distance(tank.pos, point) - 0.55 * progress -
            0.2 * std::min(clearance, 2.5);
        if (cost < best) {
            best = cost;
            escape_goal = point;
        }
    }
    return best < INF;
}

}  // namespace zcy
