#pragma once

#include "../bot.hpp"

namespace zcy {

// The first two turns matter more than a sidestep after the hulls meet.
// Try passing the scout on either side while there is still room to turn.
inline Vec Bot::cross_screen(const Tank& tank, Vec drive, bool boost) {
    const Tower& tower = towers[1-side];
    const double start = distance(tank.pos, tower.pos);
    if (tick < 30 || tick > 145 || tower.locks < 2 || assault_started_siege ||
        start > 20 || tank.hp <= 24 || plan_tower_shot(tank.pos, false, true).impact ||
        incoming_mortar_targets(tank, 6)) return drive;
    const Tank* scout = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role == "scout") scout = &foe;
    if (!scout) return drive;
    const Vec offset = scout->pos - tank.pos;
    const double gap = offset.length();
    const Vec forward = (tower.pos - tank.pos).unit();
    const bool continuing = tick < crossing_until;
    if (gap > 4.6 || !clear_shot(tank.pos, scout->pos) ||
        dot(offset, forward) < (continuing ? -.65 : .6)) return drive;
    // Inside direct range the route planner is already negotiating a wall
    // or a screen in front of the tower. Don't turn back into the corridor.
    const Vec facing{std::cos(scout->heading), std::sin(scout->heading)};
    if (!continuing && (start < 13.25 || gap < 1.45 || dot(offset.unit(), forward) < .8 ||
        (gap > 2.65 && std::abs(dot(facing, offset.unit())) < .70) ||
        (!scout->shielded && tank.reload <= 4) ||
        dot(offset.unit(), scout->velocity) > -.06 ||
        segment_distance(offset, offset + (scout->velocity - tank.velocity)*10) > 1.55))
        return drive;
    for (const Shot& shot : shots) {
        Vec from = shot.pos - tank.pos;
        if (segment_distance(from, from + shot.dir*4.8) < 1.45) return drive;
    }

    // Do not break off a clean approach. Compare the same first turn
    // against a direct pursuit and a scout cutting ahead of our runner.
    const double speed = next_move_speed(tank, boost);
    const auto progress = [&](Vec entry, int turn, double lead) {
        Vec p = tank.pos, q = scout->pos;
        double h = tank.heading, chase = scout->heading;
        double clearance = gap;
        int blocked = 0;
        for (int step = 0; step < 13; ++step) {
            const Vec course = step < turn ? entry : (tower.pos - p).unit();
            const Vec next = drive_position(p, drive_step(course, h, std::max(2.5, speed - .05625*step)));
            const Vec aim = (p + forward*lead - q).unit();
            const Vec rival = drive_position(q, drive_step(aim, chase,
                std::max(2.5, scout->speed - .05625*(step+1))));
            const double separation = segment_distance(p-q, next-rival);
            if (separation < .76) {
                ++blocked;
                continue;
            }
            clearance = std::min(clearance, separation);
            for (const auto* group : {&allies, &enemies}) {
                for (const Tank& other : *group) {
                    if (other.id == tank.id || other.id == scout->id) continue;
                    Vec drift = other.velocity * std::min(step, 4);
                    if (segment_distance(p-other.pos-drift, next-other.pos-drift) < .8) return -6.;
                }
            }
            p = next;
            q = rival;
        }
        const double gain = start - distance(p, tower.pos);
        // A marker alongside the hull is still between us and the tower
        // on many bends. Reward a clear lead and a usable firing lane.
        const double ahead = dot(p-q, forward);
        double score = gain + std::min(1.5, ahead) + std::min(1.4, clearance) - .45*blocked;
        if (ahead > .4 && plan_tower_shot(p, false, false).impact) score += 2.;
        return score;
    };
    const auto value = [&](Vec entry, int turn) {
        const double follow = progress(entry, turn, 0.);
        const double cut = progress(entry, turn, .85);
        return .65*std::min(follow, cut) + .2*follow + .15*cut;
    };
    const double normal = value(drive, 6);
    if (!continuing && normal > 2.5) return drive;
    Vec choice = drive;
    double best = std::max(-.5, normal + .35);
    const Vec axis = offset.unit();
    const Vec across{-axis.y, axis.x};
    for (double angle : {-.38, .38, -.65, .65, -.95, .95, -1.2, 1.2, -1.48, 1.48}) {
        const Vec entry = axis*std::cos(angle) + across*std::sin(angle);
        if (dot(entry, forward) < .1 || (!continuing && dot(entry,drive) < -.1)) continue;
        for (int turn : {4, 7, 10}) {
            double score = value(entry, turn);
            if (continuing) score += .65*dot(entry, crossing_axis);
            if (score > best) {
                best = score;
                choice = entry;
            }
        }
    }
    if (!continuing) {
        if (distance(choice, drive) < .12) return drive;
        crossing_until = tick + 9;
        crossing_axis = choice;
    }
    return choice;
}

}  // namespace zcy
