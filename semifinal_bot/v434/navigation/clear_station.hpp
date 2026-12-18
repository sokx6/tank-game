#pragma once

#include "../bot.hpp"

namespace zcy {

// A resource may activate under a pair already in contact. A shot
// starting inside the disc hits the resource even when aimed outwards.
// Look for a short lateral move that opens a shot on the same opponent.
inline Vec Bot::clear_station(const Tank& tank, Vec drive, bool boost) const {
    if (active_resources.empty() || tank.reload > 7 ||
        (!tank.shielded && incoming_mortar_targets(tank,5)))
        return drive;
    const double speed = next_move_speed(tank,boost);
    double yaw = tank.heading;
    Vec intended = drive_position(tank.pos,drive_step(drive,yaw,speed));
    if (std::none_of(active_resources.begin(),active_resources.end(),[&](Vec p) {
            return distance(tank.pos,p)<.76 || distance(intended,p)<.73;
        })) return drive;
    // Pushing into a stationary hull leaves us inside the station even
    // if the unobstructed step would have crossed its edge.
    for (const auto* group : {&allies,&enemies})
        for (const auto& u : *group)
            if (u.id != tank.id && segment_distance(tank.pos-u.pos,
                intended-u.pos-u.velocity)<.76) intended = tank.pos;
    for (const auto& round : shots)
        if (!tank.shielded && segment_distance(round.pos-tank.pos,
            round.pos+round.dir*3.6-tank.pos)<1.) return drive;
    const Tank* mark = nullptr;
    double range = 2.12;
    for (const auto& foe : enemies) {
        const double gap = distance(foe.pos,tank.pos);
        if (foe.shielded || gap>range || !clear_shot(tank.pos,foe.pos)) continue;
        range = gap;
        mark = &foe;
    }
    if (!mark || !resource_blocks(intended,mark->pos,.02)) return drive;
    // Hold the clear edge if the planned step would re-enter the node.
    if (!resource_blocks(tank.pos,mark->pos,.02) && range < 1.65) return {};
    Vec best = drive;
    double price = INF;
    for (int k=0;k<24;++k) {
        const Vec command{std::cos(k*PI/12),std::sin(k*PI/12)};
        Vec p = tank.pos;
        yaw = tank.heading;
        for (int dt=1; dt<=std::min(5,std::max(1,tank.reload)); ++dt) {
            const Vec q = drive_position(p,drive_step(command,yaw,
                std::max(2.5,speed-.05625*(dt-1))));
            bool blocked = false;
            for (const auto* group : {&allies,&enemies})
                for (const auto& u : *group)
                    if (u.id != tank.id &&
                        segment_distance(p-u.pos,q-u.pos)<.76) blocked = true;
            if (blocked) break;
            p = q;
            const Vec contact = mark->pos + mark->velocity*std::min(2,dt);
            const double gap = distance(contact,p);
            if (gap>1.95 || resource_blocks(p,contact,.045) || !clear_shot(p,contact)) continue;
            const double angle = std::atan2(contact.y-p.y,contact.x-p.x);
            if (std::abs(angle_difference(angle,tank.turret))>PI/5*std::max(1,tank.reload)) continue;
            const double cost = dt + std::abs(gap-1.1) - .12*dot(command,drive);
            if (cost < price) { price = cost; best = command; }
            break;
        }
    }
    return best;
}

}  // namespace zcy
