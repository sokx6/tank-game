#pragma once

// A scout following the runner at two to four cells can lead a crossing
// shot. Reverse the drive for the launch tick only, then let movement()
// handle the actual visible projectile and return to the tower route.
inline Vec Bot::slip_aim(const Tank& tank, Vec preferred, bool boost) const {
    if (tank.burst || tank.shield_hp >= 16 || tank.velocity.length() < .15 ||
        tank.reload <= 1 || preferred.length() < .4 || dot(preferred,tank.velocity) <= 0)
        return preferred;
    for (const Tank& marker : enemies) {
        if (marker.role != "scout" || !marker.reload_known || marker.reload != 1)
            continue;
        Vec origin = drive_position(marker.pos,marker.velocity);
        const Vec offset = tank.pos - origin;
        const double gap = offset.length();
        if (gap < 2.12 || gap > 4.5 || !clear_shot(origin,tank.pos) ||
            resource_blocks(origin,tank.pos)) continue;
        const int flight = int(std::ceil((gap-.92)/1.2));
        const Vec aim = offset + tank.velocity*flight;
        if (std::abs(angle_difference(std::atan2(aim.y,aim.x),marker.turret)) > PI/5)
            continue;
        const Vec axis = aim.unit();
        const Vec reverse = tank.velocity.unit()*-1.;
        double heading = tank.heading;
        const double speed = next_move_speed(tank,boost);
        const Vec next = drive_position(tank.pos,drive_step(reverse,heading,speed));
        if (distance(next,tank.pos) < .2) continue;
        for (const auto* group : {&enemies,&allies}) {
            for (const Tank& other : *group) {
                if (other.id == tank.id) continue;
                if (segment_distance(tank.pos-other.pos,next-other.pos-other.velocity) < .8 ||
                    segment_distance(tank.pos-other.pos,next-other.pos) < .8)
                    return preferred;
            }
        }
        const auto exposed = [&](Vec point, int frame, Vec ray) {
            Vec start = origin + ray*(.5+1.2*(frame-1));
            return segment_distance(point-start, point-start-ray*1.2) <= .43;
        };
        // The heading is unchanged by reverse drive. Check that rejoining
        // on the next tick clears the anticipated ray, including its tip.
        double normal_heading = tank.heading;
        Vec normal = tank.pos, rejoining = next;
        bool saving = false;
        for (int i=1; i<=flight+1; ++i) {
            const double step = std::max(2.5,speed-.05625*(i-1));
            normal = drive_position(normal,drive_step(preferred,normal_heading,step));
            if (i>1) rejoining = drive_position(rejoining,drive_step(preferred,heading,step));
            saving |= exposed(normal,i,axis);
            if (exposed(rejoining,i,axis)) return preferred;
            if (tank.role == "heavy") {
                // Do not trade a miss on a leading shot for a new hit on
                // a direct one. A reversal must keep the next tower volley.
                const Vec direct=offset.unit();
                if (exposed(rejoining,i,direct) && !exposed(normal,i,direct))
                    return preferred;
                const Vec tower=towers[1-side].pos;
                const double range=distance(rejoining,tower);
                if (range>11.45 || range>std::max(9.5,distance(normal,tower))+.25)
                    return preferred;
                if (distance(rejoining,origin+marker.velocity*(i-1))<.82) return preferred;
            }
            if (i == tank.reload && plan_tower_shot(normal,false,true,i).impact &&
                !plan_tower_shot(rejoining,false,true,i).impact) return preferred;
        }
        if (saving) return reverse;
    }
    return preferred;
}
