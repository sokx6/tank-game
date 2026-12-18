#pragma once

#include "../bot.hpp"

namespace zcy {

// Peel single-exit passages from their closed ends. Keep cells from which
// a heavy might reach the tower, and paths that can open at a gate.
inline void Bot::find_heavy_pockets() {
    const int count = width*height;
    pocket_exit.assign(count, -1);
    std::vector<char> open(count), keep(count);
    std::queue<int> leaves, wave;
    steps_to_siege.assign(count, count);
    for (int id = 0; id < count; ++id) {
        const Vec p{id%width+.5, id/width+.5};
        open[id] = free_point(p) || cover_cells[id] >= 0;
        keep[id] = distance(p, towers[1-side].pos) <= 11.5 + std::sqrt(.5) ||
                   cover_cells[id] >= 0;
        if (open[id] && !keep[id]) leaves.push(id);
        if (open[id] && cover_cells[id] < 0 && distance(p,towers[1-side].pos) <= 11.5) {
            steps_to_siege[id] = 0;
            wave.push(id);
        }
    }
    const auto connected = [&](int id, int to) {
        return to >= 0 && to < count && open[to] &&
            std::abs(id%width-to%width) + std::abs(id/width-to/width) == 1;
    };
    while (!wave.empty()) {
        const int id = wave.front();
        wave.pop();
        for (const int to : {id-width, id+width, id-1, id+1}) {
            if (!connected(id,to) || cover_cells[to] >= 0 ||
                steps_to_siege[to] <= steps_to_siege[id]+1) continue;
            steps_to_siege[to] = steps_to_siege[id]+1;
            wave.push(to);
        }
    }
    while (!leaves.empty()) {
        const int id = leaves.front();
        leaves.pop();
        if (!open[id] || keep[id]) continue;
        int degree = 0, exit = -1;
        for (const int to : {id-width, id+width, id-1, id+1}) {
            if (!connected(id,to)) continue;
            ++degree;
            exit = to;
        }
        if (degree != 1) continue;
        open[id] = false;
        pocket_exit[id] = exit;
        leaves.push(exit);
    }
}

inline Vec Bot::avoid_heavy_pocket(const Tank& tank, Vec preferred, bool boost) const {
    const Vec tower = towers[1-side].pos;
    if (distance(tank.pos, tower) <= 11.5) return preferred;
    const auto exit_at = [&](Vec p) {
        const int x = int(p.x), y = int(p.y);
        if (x < 0 || y < 0 || x >= width || y >= height) return -1;
        return pocket_exit[x+y*width];
    };
    const double speed = next_move_speed(tank, boost);
    double heading = tank.heading;
    const Vec step = drive_position(tank.pos, drive_step(preferred, heading, speed));
    const int exit = exit_at(tank.pos);
    const int x = int(tank.pos.x), y = int(tank.pos.y);
    if (x < 0 || y < 0 || x >= width || y >= height) return preferred;
    bool near = exit >= 0 || exit_at(step) >= 0;
    // A shallow alcove can be skirted in a single turn. Only anticipate
    // a long, narrow branch before the tank actually enters it.
    for (int j = std::max(0,y-2); j <= std::min(height-1,y+2); ++j) {
        for (int i = std::max(0,x-2); i <= std::min(width-1,x+2); ++i) {
            const int next = pocket_exit[i+j*width];
            if (next >= 0 && pocket_exit[next] >= 0 &&
                std::abs(next%width-x)<=1 && std::abs(next/width-y)<=1) near = true;
        }
    }
    if (!near) return preferred;
    const Tank* marker = nullptr;
    for (const Tank& e : enemies)
        if (e.role == "scout" && distance(tank.pos, e.pos) < 5.5) marker = &e;
    if (!marker) return preferred;
    // A distant shot travelling away must not cancel the turn. Let normal
    // dodging take priority if our reachable area intersects a trajectory.
    for (const Shot& shot : shots) {
        Vec before = shot.pos - tank.pos;
        for (int i = 1; i <= 7; ++i) {
            const Vec after = before + shot.dir*1.2;
            if (segment_distance(before, after) <= .6 + speed*.1*i) return preferred;
            before = after;
        }
    }
    if (incoming_mortar_targets(tank,7)) return preferred;
    if (exit >= 0) {
        const Vec out{exit%width+.5, exit/width+.5};
        if (clear_path(tank.pos, out)) return (out - tank.pos).unit();
    }
    // Take the turn before reaching the mouth. The shortest legal route
    // may first move away from the tower to clear the corner of a void.
    const int current = steps_to_siege[y*width+x];
    double shortest = INF;
    Vec bend;
    for (int j = std::max(0,y-3); j <= std::min(height-1,y+3); ++j) {
        for (int i = std::max(0,x-3); i <= std::min(width-1,x+3); ++i) {
            const int id = j*width+i;
            if (steps_to_siege[id] >= current || pocket_exit[id] >= 0) continue;
            const Vec point{i+.5,j+.5};
            if (!clear_path(tank.pos, point)) continue;
            const double travel = std::min(5., distance(tank.pos,point)*10/speed);
            bool blocked = false;
            for (const Tank& e : enemies)
                if (segment_distance(tank.pos-e.pos,point-e.pos-e.velocity*travel) < .8 ||
                    segment_distance(tank.pos-e.pos,point-e.pos) < .8) blocked = true;
            if (blocked) continue;
            const double cost = steps_to_siege[id] + .85*distance(tank.pos,point);
            if (cost < shortest) { shortest = cost; bend = point; }
        }
    }
    if (shortest < INF) return (bend-tank.pos).unit();
    if (exit_at(step) < 0) return preferred;
    // Turn at the mouth, preserving the option of going around the scout.
    // Reject moves into a second cul-de-sac or through an occupied cell.
    double best = -INF;
    Vec choice;
    for (int j = 0; j < 24; ++j) {
        const Vec dir{std::cos(PI*j/12), std::sin(PI*j/12)};
        double h = tank.heading;
        Vec p = tank.pos;
        for (int i = 1; i <= 7; ++i) {
            const Vec q = drive_position(p, drive_step(dir, h, std::max(2.5,speed-.05625*(i-1))));
            if (exit_at(q) >= 0 || segment_distance(p-marker->pos,q-marker->pos) < .76) break;
            p = q;
            if (i < 7 || distance(p, tank.pos) < .35) continue;
            const double score = 3*(distance(tank.pos, tower)-distance(p, tower))
                + distance(p, tank.pos) + std::min(2.,distance(p,marker->pos))
                + dot(dir,preferred);
            if (score > best) { best = score; choice = dir; }
        }
    }
    return choice;
}

}  // namespace zcy
