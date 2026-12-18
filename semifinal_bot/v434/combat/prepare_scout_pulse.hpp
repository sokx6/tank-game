#pragma once

#include "../bot.hpp"

namespace zcy {

// Use the last few steps of reload to choose where the tower pulse
// will put us. A pursuing scout can pin us against a wall on landing.
inline Vec Bot::prepare_scout_pulse(const Tank& scout, Vec drive, bool boost) const {
    const Tower& tower=towers[1-side];
    if (tower.shield || !tower.locks || scout.reload<2 || scout.hp<=16 ||
        distance(scout.pos,tower.pos)>7. || !plan_tower_shot(scout.pos,false,false).impact)
        return drive;
    int left=11;
    for (const auto& round : tower_rounds) {
        if (round.damage+1e-5>=tower.hp-tower.locks*75. && round.arrival>tick)
            left=std::min(left,round.arrival-tick);
    }
    if (left>10 || left>=scout.reload || incoming_mortar_targets(scout,left)) return drive;
    const Tank* guard=nullptr;
    for (const Tank& foe : enemies)
        if (foe.role=="scout" && distance(scout.pos,foe.pos)<5.) guard=&foe;
    if (!guard) return drive;
    const Vec marker=guard->pos+guard->velocity*std::min(3,left);
    const Vec landing=after_tower_pulse(scout.pos);
    if (distance(marker,landing)>4. && plan_tower_shot(landing,false,false).impact) return drive;

    const double speed=next_move_speed(scout,boost);
    auto value=[&](Vec cmd) {
        Vec p=scout.pos;
        double yaw=scout.heading;
        for (int i=0; i<left; ++i) {
            const Vec q=drive_position(p,drive_step(cmd,yaw,std::max(2.5,speed-.05625*i)));
            for (const auto* team : {&allies,&enemies}) {
                for (const Tank& u : *team) {
                    if (u.id==scout.id) continue;
                    const Vec a=u.pos+u.velocity*std::min(i,3);
                    const Vec b=u.pos+u.velocity*std::min(i+1,3);
                    if (segment_distance(p-a,q-b)<.8) return -INF;
                }
            }
            for (const auto& s : shots) {
                const Vec v=s.pos+s.dir*(1.2*i)-q;
                if (segment_distance(v,v+s.dir*1.2)<.49) return -INF;
            }
            p=q;
        }
        const Vec end=after_tower_pulse(p);
        if (!plan_tower_shot(end,false,false).impact) return -INF;
        return std::min(6.,distance(end,marker))-.35*distance(end,tower.pos);
    };
    double best=value(drive)+.25;
    Vec choice=drive;
    for (int i=0; i<24; ++i) {
        const Vec cmd{std::cos(i*PI/12),std::sin(i*PI/12)};
        const double score=value(cmd);
        if (score>best) { best=score; choice=cmd; }
    }
    return choice;
}

}  // namespace zcy
