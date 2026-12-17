#pragma once

#include "../bot.hpp"

namespace zcy {

// Intersect a failed step's swept disc with nearby grass. This is a
// navigation constraint only. Do not add an unseen vehicle to targeting.
inline bool Bot::blocked_at_grass(const Tank& tank, Vec& center) const {
    if (heavy_blocked_steps < 2 || heavy_intent.tick != tick-1 || grass.empty() ||
        distance(tank.pos,heavy_intent.start) > .02 ||
        distance(tank.pos,heavy_intent.end) < .12) return false;
    const Vec step = heavy_intent.end - tank.pos;
    for (const auto* group : {&allies,&enemies})
        for (const Tank& unit : *group)
            if (unit.id != tank.id &&
                segment_distance(tank.pos-unit.pos, heavy_intent.end-unit.pos) < 1.03)
                return false;

    // A point hidden from the start has no last sighting. Prefer the
    // feasible contact most closely aligned with the blocked translation.
    const Vec heading = step.unit();
    double best = INF;
    for (const Rect& r : grass) {
        const Vec ahead = tank.pos + heading * .84;
        const Vec p{clamp(ahead.x,r.x+.01,r.x+r.w-.01),
                    clamp(ahead.y,r.y+.01,r.y+r.h-.01)};
        const double gap = distance(p,heavy_intent.end);
        if (gap >= .76 || gap >= best || distance(p,tank.pos) < .76 ||
            !free_point(p) || !clear_shot(tank.pos,p)) continue;
        best = gap;
        center = p;
    }
    return best != INF;
}

// When the opening is sealed off, plan a complete detour. A quarter-cell
// grid resolves the one-cell passages around grass and voids. Search only
// a local window and discard paths that don't lead to a tower position.
inline bool Bot::plan_unpin(const Tank& tank, Vec blocker) {
    constexpr int radius = 25, width = radius * 2 + 1;
    constexpr int start = radius * width + radius;
    const Vec base{std::round(tank.pos.x*4)*.25, std::round(tank.pos.y*4)*.25};
    const auto point = [&](int cell) {
        if (cell == start) return tank.pos;
        return base + Vec{(cell%width-radius)*.25, (cell/width-radius)*.25};
    };
    const Vec objective = towers[1-side].pos;
    std::array<int, width*width> parent{};
    std::queue<int> pending;
    pending.push(start);
    parent[start] = -1;
    while (!pending.empty()) {
        const int cell = pending.front();
        pending.pop();
        const Vec p = point(cell);
        if (distance(p,objective) <= 11.45) {
            unpin_path.clear();
            for (int node = cell; node != start; node = parent[node])
                unpin_path.push_back(point(node));
            unpin_blocker = blocker;
            unpin_end = tick + std::min(48, 12 + int(unpin_path.size())*2);
            return true;
        }
        if (cell%width == 0 || cell%width == width-1 ||
            cell/width == 0 || cell/width == width-1) continue;
        for (int step : {-1,1,-width,width,-width-1,-width+1,width-1,width+1}) {
            const int next = cell+step;
            if (parent[next]) continue;
            const Vec q = point(next);
            if (distance(q,blocker) < .87 || !free_point(q,.395)) {
                parent[next] = -1;
                continue;
            }
            if (segment_distance(p-blocker,q-blocker) < std::min(.82,distance(p,blocker)-.001) ||
                !clear_path(p,q)) continue;
            parent[next] = cell;
            pending.push(next);
        }
    }
    return false;
}

inline Vec Bot::unpin_heavy(const Tank& tank, Vec drive, bool boost) {
    const double range = distance(tank.pos,towers[1-side].pos);
    if (range <= 11.5 || range > 18.5 || tick > 180 || tank.hp <= 16) {
        unpin_path.clear();
        return drive;
    }
    if (incoming_mortar_targets(tank,5)) return drive;
    for (const auto& shot : shots) {
        const Vec p = shot.pos - tank.pos;
        if (segment_distance(p,p+shot.dir*4.8) < 1.6) return drive;
    }
    const Tank* marker = nullptr;
    for (const auto& enemy : enemies)
        if (enemy.role == "scout" && distance(tank.pos,enemy.pos) < 2.6 &&
            clear_shot(tank.pos,enemy.pos)) marker = &enemy;
    if (tick >= unpin_end || (marker && distance(marker->pos,unpin_blocker) > .85))
        unpin_path.clear();
    if (unpin_path.empty()) {
        if (stalled_ticks[tank.id] < 4 || tick < unpin_retry) return drive;
        Vec contact;
        if (marker) {
            if (distance(marker->pos,tank.pos) > 1.35 || marker->velocity.length() > .08)
                return drive;
            contact = marker->pos;
        } else if (!blocked_at_grass(tank,contact)) return drive;
        unpin_retry = tick + 6;
        if (!plan_unpin(tank,contact)) return drive;
    }

    // The path is stored backwards. Cut corners only if the swept tank
    // clears both the terrain and the inferred obstruction. Recheck the
    // next step against current observations before overriding movement.
    const double stride = .1*next_move_speed(tank,boost);
    const Vec barrier = marker ? marker->pos : unpin_blocker;
    for (size_t i=0; i<unpin_path.size(); ++i) {
        const Vec q = unpin_path[i];
        const Vec delta = q-tank.pos;
        if (delta.length() > 3.5 || delta.length() < .08) continue;
        if (segment_distance(tank.pos-barrier,q-barrier) <
            std::min(.84,distance(tank.pos,barrier)-.001) || !clear_path(tank.pos,q)) continue;
        Vec cmd = delta.unit()*std::min(1.,delta.length()/stride);
        double yaw = tank.heading;
        const Vec next = drive_position(tank.pos,drive_step(cmd,yaw,stride*10));
        for (const auto* group : {&allies,&enemies}) {
            for (const auto& other : *group) {
                if (other.id == tank.id) continue;
                if (segment_distance(tank.pos-other.pos,next-other.pos-other.velocity) < .76)
                    return drive;
            }
        }
        unpin_path.resize(i+1);
        return cmd;
    }
    unpin_path.clear();
    return drive;
}

}  // namespace zcy
