#pragma once

#include "../bot.hpp"

namespace zcy {

// An oncoming assault and its trailing heavy may be sharing a bridge.
// Choose a free strip before meeting the first hull. Stop at mortar range:
// the exit need not go all the way through the next wall.
inline Vec Bot::pass_runner(const Tank& heavy, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    const double range = distance(heavy.pos,tower.pos);
    const double sign = tower.pos.x > heavy.pos.x ? 1. : -1.;
    const auto cancel = [&]() { runner_pass.until = -1; return drive; };
    if (tick > 125 || tower.locks != 3 || range <= 11.5 || range > 17.5 ||
        heavy.hp <= 32 || incoming_mortar_targets(heavy,5))
        return cancel();
    const Tank* runner = nullptr;
    for (const Tank& unit : enemies)
        if (unit.role == "assault") runner = &unit;
    if (!runner) return cancel();
    const Vec gap = runner->pos-heavy.pos;
    const double lead = gap.x*sign;
    const bool active = runner_pass.until >= tick;
    if (lead < -1. || lead > 6. || std::abs(gap.y) > 2.2 ||
        (!active && (lead < 1.6 || runner->velocity.x*sign > -.12 ||
                     std::abs(gap.y) > 1.15 || !clear_shot(heavy.pos,runner->pos))))
        return cancel();

    // Predict both a straight pass and a few more frames of lateral drift.
    // Check each swept segment, including the space a second vehicle needs.
    const double speed = next_move_speed(heavy,boost);
    double best = -INF, lane = 0;
    Vec result;
    const auto command = [sign](Vec p, double y) {
        return Vec{sign*std::max(.35,std::abs(y-p.y)),y-p.y}.unit();
    };
    // After a dodge, do not oscillate between both sides of a moving
    // runner. Recheck the next step and reserve the loaded round only
    // while the chosen strip remains reachable.
    if (active) {
        const Vec cmd = command(heavy.pos,runner_pass.lane);
        double yaw = heavy.heading;
        const Vec next = drive_position(heavy.pos,drive_step(cmd,yaw,speed));
        if (stalled_ticks[heavy.id] > 6 || (next.x-heavy.pos.x)*sign < -.01) return cancel();
        for (const Shot& shot : shots)
            if (segment_distance(shot.pos-next,shot.pos+shot.dir*1.2-next)<.5) return drive;
        for (const auto* group : {&allies,&enemies})
            for (const Tank& other : *group)
                if (other.id != heavy.id && other.id != runner->id &&
                    segment_distance(heavy.pos-other.pos,next-other.pos-other.velocity)<.76)
                    return drive;
        // Against the edge, reversing pulls the marker along with us.
        // Hold the line through a brief cancellation of both moves.
        if (segment_distance(heavy.pos-runner->pos,next-runner->pos-runner->velocity)<.76 &&
            std::abs(heavy.pos.y-runner->pos.y)<.68) return cancel();
        reaching_volley = tick;
        return cmd;
    }
    const auto consider = [&](double y) {
        if (std::abs(y-heavy.pos.y) > 1.85) return;
        Vec p = heavy.pos, first;
        double yaw = heavy.heading, clearance = 1.3;
        for (int step = 0; step < 28; ++step) {
            const Vec cmd = command(p,y);
            if (!step) first = cmd;
            const Vec q = drive_position(p,drive_step(cmd,yaw,std::max(2.5,speed-.05625*step)));
            if (step > 2 && (q.x-p.x)*sign < .04) return;
            for (const auto* group : {&allies,&enemies}) {
                for (const Tank& unit : *group) {
                    if (unit.id == heavy.id || std::abs(unit.pos.y-p.y) > 4.) continue;
                    const bool oncoming = unit.velocity.x*sign < -.10;
                    const auto at = [&](int t, int drift) {
                        const int run = oncoming ? std::min(14,t) : std::min(4,t);
                        return unit.pos + Vec{unit.velocity.x*run,unit.velocity.y*std::min(drift,t)};
                    };
                    for (int drift : {1,3}) {
                        const double d = segment_distance(p-at(step,drift),q-at(step+1,drift));
                        if (d < .765) return;
                        if (unit.side != side) clearance = std::min(clearance,d);
                    }
                }
            }
            if (step < 6) {
                for (const Shot& shot : shots) {
                    const Vec now = shot.pos + shot.dir*(1.2*step);
                    if (segment_distance(now-q,now+shot.dir*1.2-q) < .52) return;
                }
            }
            for (const Artillery& shell : artillery)
                if (shell.ticks == step+1 && distance(shell.pos,q) <= 2.5) return;
            p = q;
            if (distance(p,tower.pos) > 11.47) continue;
            const double score = 5.*clearance - step - .25*std::abs(y-tower.pos.y);
            if (score > best) { best = score; lane = y; result = first; }
            return;
        }
    };
    for (double d : {.82,1.,1.25,1.5}) {
        consider(runner->pos.y-d);
        consider(runner->pos.y+d);
    }
    for (const Rect& wall : obstacles) {
        const double begin = sign > 0 ? wall.x-heavy.pos.x : heavy.pos.x-wall.x-wall.w;
        if (begin > lead || begin+wall.w < 0) continue;
        consider(wall.y-.385);
        consider(wall.y+wall.h+.385);
    }
    if (best == -INF) return drive;
    runner_pass = {lane,tick+std::min(26,15+int(lead*2))};
    reaching_volley = tick;
    return result;
}

}  // namespace zcy
