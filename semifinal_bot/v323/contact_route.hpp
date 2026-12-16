#pragma once

// Run after the approach overrides. A stopped marker can still drive into
// the next step, cancelling both vehicles. Search a short turn followed by
// the actual route leg, including visible rounds and mortar impacts.
inline Vec Bot::contact_route(const Tank& tank, Vec drive, Vec waypoint, bool boost) {
    const bool heavy = tank.role == "heavy";
    if (plan_tower_shot(tank.pos, heavy, true).impact) return drive;
    const Tank* marker = nullptr;
    for (const Tank& enemy : enemies) {
        if (enemy.role == "scout" && distance(tank.pos, enemy.pos) < 2.4 &&
            clear_shot(tank.pos, enemy.pos) &&
            (!marker || distance(tank.pos, enemy.pos) < distance(tank.pos, marker->pos)))
            marker = &enemy;
    }
    if (!marker) return drive;
    const Vec tower = towers[1-side].pos;
    const double speed = next_move_speed(tank, boost);
    constexpr int horizon = 12;
    struct Rollout { double score, damage; int blocked; };
    const auto roll = [&](Vec entry, int turn, int mode) {
        Vec p = tank.pos, q = marker->pos;
        double yaw = tank.heading, rival_yaw = marker->heading;
        int blocked = 0;
        double damage = 0, exposure = 0;
        std::vector<bool> hit(shots.size(), false);
        bool first_window = false;
        for (int step = 1; step <= horizon; ++step) {
            Vec cmd = step <= turn ? entry : (waypoint-p).unit();
            if (step > turn && distance(p, waypoint) < .2) cmd = {};
            const Vec delta = drive_step(cmd, yaw, std::max(2.5, speed-.05625*(step-1)));
            Vec next = drive_position(p, delta);
            Vec rival = q;
            if (mode == 1) rival = drive_position(q, marker->velocity);
            if (mode == 2) rival = drive_position(q, drive_step((p-q).unit(), rival_yaw,
                std::max(2.5, marker->speed-.05625*step)));
            bool collision = segment_distance(p-q, next-rival) < .7601;
            for (const auto* group : {&allies, &enemies}) {
                for (const Tank& other : *group) {
                    if (other.id == tank.id || other.id == marker->id) continue;
                    Vec start = other.pos + other.velocity*std::min(step-1, 4);
                    Vec end = other.pos + other.velocity*std::min(step, 4);
                    if (!free_point(start)) start = other.pos;
                    if (!free_point(end)) end = start;
                    if (segment_distance(p-start, next-end) < .7601) collision = true;
                    if (segment_distance(q-start, rival-end) < .7601) rival = q;
                }
            }
            if (collision) { next = p; rival = q; }
            if (delta.length() > .03 && distance(p, next) < .02) ++blocked;
            p = next;
            q = rival;
            for (size_t i = 0; i < shots.size(); ++i) {
                const Shot& shot = shots[i];
                const Vec start = shot.pos + shot.dir*(1.2*(step-1));
                const Vec end = start + shot.dir*1.2;
                if (!hit[i] && segment_distance(p-start, p-end) <= .42 &&
                    clear_shot(shot.pos, p) && !resource_blocks(shot.pos, p)) {
                    hit[i] = true;
                    damage += 24; // Role is absent from the shot tuple.
                }
            }
            for (const Artillery& shell : artillery)
                if (shell.ticks == step) damage += mortar_damage_at(distance(p, shell.pos));
            // Preserve a loaded tower window. This is a route repair,
            // so getting away without recovering tower fire has less value.
            if (!first_window && step >= tank.reload &&
                plan_tower_shot(p, heavy, true, step).impact) first_window = true;
            const int release = std::max(1, marker->reload);
            if (!tank.shielded && step == release) {
                const Vec gun{std::cos(marker->turret), std::sin(marker->turret)};
                const Vec offset = p-q;
                const double along = dot(offset, gun);
                const double across = std::abs(offset.x*gun.y-offset.y*gun.x);
                if (along > .3 && along < 4 && across < .9 && clear_shot(q, p))
                    exposure += 2*(.9-across);
            }
        }
        damage = tank.shielded ? 0 : std::max(0., damage-tank.shield_hp);
        const double progress = distance(tank.pos, waypoint)-distance(p, waypoint);
        const double toward_tower = distance(tank.pos, tower)-distance(p, tower);
        const double travel = distance(tank.pos, p);
        double score = 3*progress + 2*toward_tower + travel - .9*blocked-exposure;
        if (first_window) score += 7;
        return Rollout{score, damage, blocked};
    };
    const auto evaluate = [&](Vec entry, int turn) {
        Rollout result{INF, 0, 0};
        for (int mode = 0; mode < 3; ++mode) {
            const Rollout sample = roll(entry, turn, mode);
            result.score = std::min(result.score, sample.score);
            result.damage = std::max(result.damage, sample.damage);
            result.blocked = std::max(result.blocked, sample.blocked);
        }
        return result;
    };
    const Rollout original = evaluate(drive, horizon);
    if (original.blocked < 2) return drive;
    Vec best = drive;
    double value = original.score - 2*original.damage;
    const auto remembered = contact_turn.find(tank.id);
    const bool committed = remembered != contact_turn.end() && tick < remembered->second.first;
    for (int i = -1; i < 20; ++i) {
        const Vec entry = i < 0 ? (tank.pos-marker->pos).unit() :
            Vec{std::cos(PI*i/10), std::sin(PI*i/10)};
        for (int turn : {3, 6, 9}) {
            const Rollout option = evaluate(entry, turn);
            if (option.damage > original.damage+.01 || option.blocked >= original.blocked) continue;
            double score = option.score - 2*option.damage;
            if (committed) score += .8*dot(entry, remembered->second.second);
            if (score > value+1.) { value = score; best = entry; }
        }
    }
    if (distance(best, drive) > .05 && !committed) contact_turn[tank.id] = {tick+3, best};
    return best;
}
