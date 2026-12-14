#pragma once

// Dodge first. On the way back a direct vector to a point beyond a
// one-cell passage can keep sliding along its outer wall. Align the
// hull on the centreline, then cross before resuming the regular route.
inline Vec Bot::resume_passage(const Tank& tank, Vec current, bool boost) {
    if (!team_lane || tick < 25 || tick > 105 || towers[1-side].locks < 3 ||
        plan_tower_shot(tank.pos, false, true).impact) return current;
    if (!shots.empty() || !artillery.empty() || tick <= detour_until) return current;
    for (const auto& e : enemies)
        if (distance(e.pos, tank.pos) < 3.5) return current;
    if (passage_until < tick) {
        const auto* path = team_lane->points[1];
        const int cursor = lane_cursor[1];
        const double sign = side == 0 ? 1 : -1;
        double best = INF;
        for (int i=std::max(0,cursor-1); i<std::min(32,cursor+7); ++i) {
            const Vec mid{std::floor(path[i].x)+.5, std::floor(path[i].y)+.5};
            const double ahead = sign*(mid.x-tank.pos.x);
            if (ahead < .65 || ahead > 3.5 || std::abs(mid.y-tank.pos.y)>2.4 ||
                std::abs(path[i].y-mid.y)>.13 || !free_point(mid) ||
                free_point(mid+Vec{0,.25}) || free_point(mid-Vec{0,.25})) continue;
            const Vec run{sign,0};
            const Vec aim = mid + run*.75;
            if (!clear_path(mid,aim)) continue;
            const Vec entry{tank.pos.x,mid.y};
            if (!clear_path(tank.pos,entry) || !clear_path(entry,aim) ||
                enemy_blocks_path(tank,entry)) continue;
            const double cost = distance(tank.pos,entry)+ahead;
            if (cost < best) {
                best=cost;
                passage_entry=entry;
                passage_exit=aim;
            }
        }
        if (best==INF) return current;
        passage_until=tick+22;
    }
    if (distance(tank.pos,passage_exit)<.24) {
        passage_until=-1;
        return current;
    }
    const bool aligned = clear_path(tank.pos,passage_exit);
    Vec delta = (aligned ? passage_exit : passage_entry)-tank.pos;
    if (delta.length() < .03 || !clear_path(tank.pos,tank.pos+delta)) {
        passage_until=-1;
        return current;
    }
    for (const auto& ally : allies)
        if (ally.id!=tank.id && segment_distance(tank.pos-ally.pos,
            tank.pos+delta-ally.pos-ally.velocity*3)<.8) return current;
    return delta.unit()*std::min(1.,10*delta.length()/next_move_speed(tank,boost));
}
