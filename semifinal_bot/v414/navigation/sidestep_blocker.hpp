#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout can remain motionless when a nearby tank blocks its planned route.
// Search for a short safe sidestep, including a step that opens space from
// an existing close contact, then let normal pathfinding resume.
inline Vec Bot::sidestep_blocker(const Tank& tank, Vec drive, Vec waypoint, bool boost) const {
    const auto stalled = stalled_ticks.find(tank.id);
    if (tank.role!="scout" || tank.hp<=16 || stalled==stalled_ticks.end() ||
        stalled->second<4 || plan_tower_shot(tank.pos,false,true).impact ||
        incoming_mortar_targets(tank,5)) return drive;
    const double speed=next_move_speed(tank,boost);
    double yaw=tank.heading;
    const Vec intended=drive_position(tank.pos,drive_step(drive,yaw,speed));
    const Tank* blocker=nullptr;
    double nearest=1.6;
    for (const auto* group : {&allies,&enemies}) {
        for (const Tank& other : *group) {
            if (other.id==tank.id) continue;
            const double gap=distance(tank.pos,other.pos);
            if (gap>=nearest || segment_distance(tank.pos-other.pos,
                    intended-other.pos-other.velocity)<.98) continue;
            nearest=gap;
            blocker=&other;
        }
    }
    const Vec tower=(towers[1-side].pos-tank.pos).unit();
    const Vec preferred=drive.unit();
    double best=-INF;
    Vec selected=drive;
    for (int i=0;i<32;++i) {
        const Vec command{std::cos(i*PI/16),std::sin(i*PI/16)};
        Vec p=tank.pos;
        double heading=tank.heading;
        bool clear=true;
        for (int step=0;step<4;++step) {
            const Vec q=drive_position(p,drive_step(command,heading,
                std::max(2.5,speed-.05625*step)));
            if (distance(q,p)<.08) { clear=false; break; }
            for (const Tank& ally : allies) {
                if (ally.id==tank.id) continue;
                const Vec a=ally.pos+ally.velocity*std::min(step,3);
                const Vec b=ally.pos+ally.velocity*std::min(step+1,3);
                const double before=distance(p,a);
                const double after=distance(q,b);
                if (segment_distance(p-a,q-b)<.79 &&
                    (before>=.79 || after<=before+.01)) { clear=false; break; }
            }
            if (!clear) break;
            for (const Tank& enemy : enemies) {
                const Vec a=enemy.pos+enemy.velocity*std::min(step,3);
                const Vec b=enemy.pos+enemy.velocity*std::min(step+1,3);
                const double before=distance(p,a);
                const double after=distance(q,b);
                if (after<.84 && (before>=.84 || after<=before+.01)) {
                    clear=false;
                    break;
                }
            }
            if (!clear) break;
            for (const Shot& shot : shots) {
                const Vec a=shot.pos+shot.dir*(step*1.2)-q;
                if (segment_distance(a,a+shot.dir*1.2)<.52) { clear=false; break; }
            }
            if (!clear) break;
            p=q;
        }
        if (!clear || !clear_path(p,waypoint)) continue;
        const double gain=distance(tank.pos,waypoint)-distance(p,waypoint);
        const double clearance=blocker ? distance(p,blocker->pos+blocker->velocity*3.0) : 0.0;
        const double lateral=std::abs(command.x*preferred.y-command.y*preferred.x);
        const double forward=dot(command,preferred);
        const double score=2.5*gain+std::min(2.0,clearance)+.55*dot(command,tower)+
            .25*forward+(blocker ? 0.0 : 1.2*lateral-.9*std::max(0.0,forward));
        if (score>best) { best=score; selected=command; }
    }
    return best>-INF ? selected : drive;
}

}  // namespace zcy
