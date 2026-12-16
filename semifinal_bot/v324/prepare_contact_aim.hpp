#pragma once

// Turret preparation is independent of spending the next round. A close
// opponent may cross the barrel during a reload, so long extrapolation
// toward its release-time position needlessly swings the turret away.
inline bool Bot::prepare_contact_aim(const Tank& tank, Vec origin, Vec drive,
                                    bool boost, Vec& target) const {
    if (tank.role != "assault" || tank.reload <= 1) return false;
    const Tank* contact = nullptr;
    for (const Tank& enemy : enemies) {
        const double gap = distance(origin, enemy.pos);
        if (enemy.shielded || gap > 3.4 || !clear_shot(origin, enemy.pos) ||
            (gap > 2.2 && resource_blocks(origin, enemy.pos, .02))) continue;
        if (!contact || gap < distance(origin, contact->pos)) contact = &enemy;
    }
    if (!contact) return false;

    // Leave up to half a turn for returning to the tower. Do not change
    // preparation when the current movement is about to expose its lane.
    Vec p = tank.pos;
    double heading = tank.heading;
    const double speed = next_move_speed(tank, boost);
    for (int step = 1; step <= 5; ++step) {
        Vec next = drive_position(p, drive_step(drive, heading,
            std::max(2.5, speed-.05625*(step-1))));
        for (const auto* group : {&allies, &enemies}) {
            for (const Tank& other : *group) {
                if (other.id == tank.id) continue;
                const Vec before = other.pos + other.velocity*std::min(step-1, 3);
                const Vec after = other.pos + other.velocity*std::min(step, 3);
                if (segment_distance(p-before, next-after) < .76) next = p;
            }
        }
        p = next;
        if (plan_tower_shot(p, false, true, step).impact) return false;
    }
    target = contact->pos;
    const Vec next = contact->pos + contact->velocity;
    if (distance(origin, contact->pos) > 1.7 &&
        free_point(next) && clear_shot(origin, next)) target = next;
    return true;
}
