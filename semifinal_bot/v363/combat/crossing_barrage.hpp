#pragma once

#include "../bot.hpp"

namespace zcy {

// A scout leading a mortar into the same passage can block the last
// few cells of the opening. Compare an additional shell with the earliest
// credible tower release, including the turn around the advancing screen.
inline DuelShot Bot::crossing_barrage(const Tank& heavy, Vec origin, double heading) const {
    const Vec tower = towers[1-side].pos;
    const double gap = distance(origin,tower);
    if (tick < 30 || tick > 58 || heavy.reload > 1 || heavy.hp <= 48 ||
        towers[1-side].hp < 300 || gap < 15. || heavy.speed > 2.51 ||
        heavy.boost_cooldown <= 36) return {};
    const Tank *marker = nullptr, *gun = nullptr;
    for (const Tank& foe : enemies) {
        if (foe.role == "scout") marker = &foe;
        if (foe.role == "heavy") gun = &foe;
    }
    if (!marker || !gun || gun->shielded || distance(marker->pos,gun->pos) > 3.6 ||
        distance(origin,gun->pos) > 11.5 || distance(origin,marker->pos) < 3. ||
        dot(marker->velocity,(origin-marker->pos).unit()) < .10 ||
        dot(gun->velocity,(origin-gun->pos).unit()) < .09) return {};
    // The incoming scout must be able to intercept our route. Do not
    // shoot a distant pair travelling past a different opening.
    const Vec toward = (tower-origin).unit();
    const Vec separation = marker->pos-origin;
    if (segment_distance(separation,separation+(marker->velocity-toward*.25)*22.) > 3.)
        return {};

    // Model plausible short turns into the tower arc. A straight line
    // that cuts a wall is not a usable firing position. Keep the loaded
    // round if even one approach can deliver an early, strong blast.
    for (int i=-8; i<=8; ++i) {
        const double angle = std::atan2(toward.y,toward.x)+i*PI/16;
        const Vec entry{std::cos(angle),std::sin(angle)};
        for (int turn : {6,14,26}) {
            Vec p=origin;
            double yaw=heading, pursuit_yaw=marker->heading;
            Vec pursuit=drive_position(marker->pos,marker->velocity);
            for (int step=1; step<35; ++step) {
                const Vec cmd=step<=turn ? entry : (tower-p).unit();
                const Vec q=drive_position(p,drive_step(cmd,yaw,2.5));
                // A marker coming head-on can turn into our path after
                // spotting the heavy. A pass must also clear that chase.
                const Vec chase=drive_position(pursuit,drive_step((p-pursuit).unit(),
                    pursuit_yaw,std::max(2.5,marker->speed-.05625*(step+1))));
                bool blocked=segment_distance(p-pursuit,q-chase)<.76;
                pursuit=chase;
                for (const Tank* foe : {marker,gun}) {
                    const Vec a=foe->pos+foe->velocity*std::min(12,step);
                    const Vec b=foe->pos+foe->velocity*std::min(12,step+1);
                    if (segment_distance(p-a,q-b)<.76) blocked=true;
                }
                if (blocked) break;
                p=q;
                const double d=distance(p,tower);
                if ((step<=24 && d<=11.5) || (step<=30 && d<=10.5) || d<=9.5)
                    return {};
            }
        }
    }

    // Use the actual flight time of each landing, not the flight time
    // to the current enemy position. Hedge straight motion against a
    // slowdown at the bend, and never count shield damage as a hit.
    const auto future = [&](const Tank& unit,int ticks) {
        Vec p=unit.pos;
        for (int t=0;t<ticks;++t) p=drive_position(p,unit.velocity);
        return p;
    };
    DuelShot best;
    double value=0.;
    for (int dt=6;dt<=11;++dt) {
        const Vec cruising=future(*gun,dt), braking=future(*gun,dt/2);
        for (double lead : {.5,.75,1.}) {
            const Vec offset=braking+(cruising-braking)*lead-origin;
            const double length=std::min(9.,offset.length());
            if (length<1. || 1+std::max(5,int(std::ceil(length/.9)))!=dt ||
                std::abs(angle_difference(std::atan2(offset.y,offset.x),heavy.turret))>PI/5) continue;
            const Vec aim=origin+offset.unit()*length;
            const double low=mortar_damage_at(distance(aim,braking));
            const double high=mortar_damage_at(distance(aim,cruising));
            if (std::min(low,high)<21.) continue;
            double score=.4*low+.6*high;
            for (const Tank& foe : enemies)
                if (foe.id!=gun->id && !foe.shielded)
                    score+=.5*mortar_damage_at(distance(aim,future(foe,dt)));
            if (score>value) {
                value=score;
                best={aim,high,dt,score,gun->id};
            }
        }
    }
    return best;
}

}  // namespace zcy
