#pragma once

#include "../bot.hpp"

namespace zcy {

// After the second pulse the short route along the lake tower leads
// straight into a marker hidden by the grass. Keep full-damage reach
// on the near bank and let the tower shield absorb the travel time.
inline Vec Bot::lake_barrage(const Tank& tank, Vec drive, bool boost) {
    if (field_name!=u8"东九·湖光" || side!=0 || towers[1].locks>1 ||
        tank.pos.y<13.8 || tank.pos.y>16.1 || tank.pos.x>26.8 || tank.pos.x<20.5 ||
        incoming_mortar_targets(tank,8)) return drive;
    if (tick>lake_barrage_until) {
        if (towers[1].shield<20 || towers[1].locks!=1 ||
            tank.pos.x<24. || tank.hp<=32) return drive;
        bool closing=false;
        for (const Tank& e:enemies)
            if (e.role=="scout" && e.pos.x>24. && e.pos.y<tank.pos.y &&
                e.velocity.y>.06 && distance(tank.pos,e.pos)<4.) closing=true;
        if (!closing) return drive;
        lake_barrage_until=tick+102;
    }
    const Vec station{22.15,15.22};
    const Vec goal=clear_path(tank.pos,station) ? station : Vec{25.5,15.1};
    return safe_mortar_steer(tank,goal,drive,boost);
}

// When the lower scout spots a lone enemy mortar crossing the gardens,
// both direct-fire tanks can still be in the upper choke. Cut inside the
// narrow wall before entering it. Leave the outer route to our runner.
inline Vec Bot::roof_inside_pass(const Tank& tank, Vec drive, bool boost) {
    if (side!=1 || field_name!=u8"光谷·屋顶花园" || tick<42 || tick>113 ||
        tank.pos.x<14.9 || towers[0].locks!=3) return drive;
    // The runner can remain unseen until after our turn radius takes
    // us past the last ramp. A central scout and mortar leave the
    // northern exit unobserved. Take the sheltered ramp before contact.
    if (!roof_inside && tick<=46 && tank.pos.x>=21.4 && tank.pos.y<7.2) {
        bool scout=false, mortar=false, north=false;
        for (const auto& e:enemies) {
            if (e.role=="assault" && e.pos.y<7.) north=true;
            if (e.role=="scout" && e.pos.y>9. && e.pos.y<13.) scout=true;
            if (e.role=="heavy" && e.pos.y>11. && e.pos.y<14.) mortar=true;
        }
        if (north || (scout && mortar)) roof_inside=true;
    }
    if (!roof_inside) {
        if (tick>46 || tank.pos.y>8. || tank.pos.x<21.4) return drive;
        bool low_mortar=false;
        for (const Tank& e:enemies) {
            if (e.role!="heavy" && e.pos.y>9.) return drive;
            if (e.role=="heavy" && e.pos.y>16.3 && e.pos.x>=12.) low_mortar=true;
        }
        if (!low_mortar) return drive;
        roof_inside=true;
    }
    if (tank.pos.y<8. && tank.pos.x>21.54)
        return safe_mortar_steer(tank,{21.28,7.37},drive,boost);
    constexpr Vec bends[]={{14.5,11.83},{17.2,11.84},{20.98,11.82},{21.24,9.55}};
    for (const auto& p:bends) {
        if (p.x>tank.pos.x+.35 || p.y<tank.pos.y-.65 || !clear_path(tank.pos,p)) continue;
        return safe_mortar_steer(tank,p,drive,boost);
    }
    return drive;
}

// A marker following the last pulse can trap the red mortar in the
// three-sided pocket. Round the free end of the inner wall instead.
// The wall screens direct fire without obstructing our mortar.
inline Vec Bot::moon_cover(const Tank& tank, Vec drive, bool boost) {
    if (side!=0 || field_name!=u8"青年园·月下回廊" || towers[1].locks ||
        (towers[0].locks==0 && tick>moon_cover_until)) return drive;
    if (tick>moon_cover_until) {
        if (towers[1].shield<16 || tank.pos.x<24.2 || tank.pos.x>26.58 ||
            tank.pos.y<8.32 || tank.pos.y>9.61) return drive;
        bool chased=false;
        for (const auto& enemy:enemies) {
            if (enemy.role=="scout" && enemy.pos.x>tank.pos.x &&
                enemy.velocity.x<-.09 && distance(tank.pos,enemy.pos)<6.3)
                chased=true;
        }
        if (!chased) return drive;
        moon_cover_until=tick+54;
    }
    if (tank.pos.x>24.60 && tank.pos.y<10.0)
        return safe_mortar_steer(tank,{24.48,9.47},drive,boost);
    if (tank.pos.y<11.54)
        return safe_mortar_steer(tank,{24.5,11.72},drive,boost);
    return safe_mortar_steer(tank,{21.66,12.6},drive,boost);
}

// The opposing scout can be driving even if its observed displacement
// is zero. Turn out of the predicted contact before the second
// vehicle seals the north side of the passage.
inline Vec Bot::roof_unpin(const Tank& tank, Vec drive, bool boost) const {
    if (side!=0 || field_name!=u8"光谷·屋顶花园" || towers[1].locks!=3 ||
        tank.pos.x<20.42 || tank.pos.x>21.52 || tank.pos.y<10.85 || tank.pos.y>11.7 ||
        incoming_mortar_targets(tank,6)) return drive;
    for (const auto& e:enemies) {
        if (e.role!="scout" || e.pos.y<tank.pos.y+.55 || distance(tank.pos,e.pos)>1.52 ||
            (e.velocity.y>-.08 && !heavy_blocked_steps && distance(tank.pos,e.pos)>1.))
            continue;
        const Vec goal{21.54,10.76};
        if (!clear_path(tank.pos,goal)) return drive;
        const Vec cmd=(goal-tank.pos).unit();
        double yaw=tank.heading;
        const Vec next=tank.pos+drive_step(cmd,yaw,next_move_speed(tank,boost));
        if (!free_point(next)) return drive;
        for (const auto& u:allies)
            if (u.id!=tank.id && distance(next,u.pos+u.velocity)<.81) return drive;
        return cmd;
    }
    return drive;
}

inline Vec Bot::safe_mortar_steer(const Tank& tank, Vec goal, Vec drive, bool boost) const {
    if (!clear_path(tank.pos,goal) || incoming_mortar_targets(tank,8)) return drive;
    const double speed=next_move_speed(tank,boost);
    const Vec delta=goal-tank.pos;
    const Vec steer=delta.unit()*std::min(1.,10.*delta.length()/speed);
    double yaw=tank.heading;
    const Vec next=drive_position(tank.pos,drive_step(steer,yaw,speed));
    for (const auto* group:{&allies,&enemies})
        for (const Tank& other:*group)
            if (tank.id!=other.id && segment_distance(tank.pos-other.pos,
                next-other.pos-other.velocity)<.82) return drive;
    for (const auto& shot:shots) {
        const Vec d=shot.pos-next;
        if (segment_distance(d,d+shot.dir*3.6)<.88) return drive;
    }
    return steer;
}

// Keep the mortar on the safe edge of a narrow pass. Calls to
// steer_flank preserve the normal response to direct and indirect fire.
inline Vec Bot::clear_mortar_pass(const Tank& tank, Vec drive, bool boost) const {
    // At the lake bridge the scout may force repeated cancelled steps.
    // Clear the outer bend without crossing the lower pier at (20,13).
    if (side==1 && field_name==u8"东九·湖光" && tick>=40 && tick<140 &&
        tank.pos.y>11.25 && tank.pos.y<13.7 && tank.pos.x>14.6 && tank.pos.x<21.4 &&
        towers[0].locks==3 && !incoming_mortar_targets(tank,6)) {
        for (const Tank& marker:enemies) {
            const double gap=tank.pos.x-marker.pos.x;
            if (marker.role!="scout" || gap<-.15 || gap>6.5 ||
                marker.pos.y<10.75 || marker.pos.y>13.9) continue;
            if (gap>1.25 && marker.pos.y>11.65 && marker.pos.y<12.6 &&
                marker.velocity.x>.11 && tank.pos.x>18.2 && tank.pos.x<20.7) {
                const Vec exit{18.42,13.56};
                const Vec bend=clear_path(tank.pos,exit) ? exit : Vec{19.64,12.65};
                if (clear_path(tank.pos,bend)) return steer_flank(tank,bend,drive,boost);
            }
            const double eta=std::clamp(gap/std::max(.15,.25+marker.velocity.x),0.,7.);
            const double y=marker.pos.y+eta*marker.velocity.y;
            const double lane=y>12.28 ? 11.42 : 13.55;
            const Vec bend{tank.pos.x-std::clamp(gap*.44,.32,1.6),lane};
            if (!clear_path(tank.pos,bend)) continue;
            return steer_flank(tank,bend,drive,boost);
        }
    }
    // Use the two spawn lanes instead of crossing the middle in tandem.
    // Fire across the void while the runner approaches on the lower bank.
    if (!roof_inside && side==1 && field_name==u8"光谷·屋顶花园" && tick<105 &&
        tank.pos.x>11.5 && tank.pos.y<9.8 && tank.hp>24 &&
        towers[0].locks==3 && !plan_tower_shot(tank.pos,true,true).impact) {
        // The wall ends above x=18. Turn immediately after it if a
        // visible scout is guarding the lower edge of the shelf.
        if (tank.pos.x<20.2 && tank.pos.x>14.6 &&
            std::any_of(enemies.begin(),enemies.end(),[&](const Tank& enemy) {
                return enemy.role=="scout" && enemy.pos.y>5.6 && enemy.pos.y<8.3 &&
                    enemy.pos.x<tank.pos.x+.35 && enemy.pos.x>tank.pos.x-6.5;
            })) {
            for (const Vec point:{Vec{14.55,4.58},Vec{15.8,4.75},Vec{17.55,5.42}}) {
                if (point.x>tank.pos.x-.05 || !clear_path(tank.pos,point)) continue;
                return steer_flank(tank,point,drive,boost);
            }
        }
        constexpr Vec shelf[]={{11.05,6.45},{14.58,6.08},{16.72,6.20},
                              {19.58,6.26},{22.1,6.5},{23.6,7.48},
                              {25.55,7.98},{27.6,8.06}};
        for (const Vec point:shelf) {
            if (point.x>tank.pos.x-.10 || !clear_path(tank.pos,point) ||
                enemy_blocks_path(tank,point)) continue;
            return steer_flank(tank,point,drive,boost);
        }
    }
    if (side==1 && field_name==u8"喻园·折线草廊" && tick>=27 && tick<84 &&
        tank.pos.x>15.6 && tank.pos.x<25.6 && tank.pos.y>7. && tank.pos.y<10.85) {
        // The northbound runner disappears in the grass just before a
        // double shot across the bend. Pass above its line while the
        // scout shields the exit. Leave space below the single wall.
        if (tick-screen_grass_seen<=27 && tank.pos.x>16.25 && tank.pos.x<23.5) {
            for (const Vec q : {Vec{20.85,7.52},Vec{19.4,7.52},Vec{16.12,7.51}})
                if (q.x<tank.pos.x-.04 && clear_path(tank.pos,q))
                    return safe_mortar_steer(tank,q,drive,boost);
        }
        if (tank.pos.y<=8.) return drive;
        // Keep travelling during the first reload. Reversing near the
        // grass gives their shield enough time to cap the upper corridor.
        const Vec path[] = {{15.45,10.42},{16.7,10.50},{20.35,9.52},{21.55,8.57}};
        for (const Vec point:path) {
            if (point.x>tank.pos.x-.15 || !clear_path(tank.pos,point) ||
                enemy_blocks_path(tank,point)) continue;
            return steer_flank(tank,point,drive,boost);
        }
    }
    // The station wall ends at y=8. A scout turning up from mid can stop
    // the heavy exactly as the normal steering turns toward the tower.
    // Clear its projected intercept before resuming the diagonal.
    if (side==1 && field_name==u8"珞喻·雨夜车站" && tick>=36 && tick<=54 &&
        tank.pos.x<22.63 && tank.pos.x>19.45 && tank.pos.y<8.9 &&
        !incoming_mortar_targets(tank,8)) {
        const Vec corner=tank.pos.x>20.57 ? Vec{20.44,8.443} : Vec{17.31,8.39};
        if (clear_path(tank.pos,corner) && !enemy_blocks_path(tank,corner)) {
            // A one-tick stop costs the entire pass if the shielded scout
            // is already closing. Bound the risk to one direct hit and
            // never take that risk for an uncontested crossing.
            const bool closing=std::any_of(enemies.begin(),enemies.end(),[](const Tank& e){
                return e.role=="scout" && e.pos.x>15. && e.pos.x<18. &&
                       e.pos.y>10. && e.pos.y<13.5 && e.velocity.y<-.09;
            });
            if (closing && tank.hp>=90) {
                const Vec cmd=(corner-tank.pos).unit();
                Vec pos=tank.pos;
                double yaw=tank.heading;
                int hits=0;
                for (const auto& shell:shots) {
                    Vec p=pos;
                    double h=yaw;
                    for (int i=0;i<5;++i) {
                        p=drive_position(p,drive_step(cmd,h,next_move_speed(tank,boost)));
                        const Vec d=shell.pos+shell.dir*(1.2*i)-p;
                        if (segment_distance(d,d+shell.dir*1.2)<.46) { ++hits; break; }
                    }
                }
                if (hits<=1) return cmd;
            }
            return steer_flank(tank,corner,drive,boost);
        }
    }
    if (side!=1 || field_name!=u8"珞喻·雨夜车站" || tick<47 || tick>85 ||
        tank.pos.x<15.55 || tank.pos.x>19.65 || tank.pos.y<8.35 || tank.pos.y>9.2 ||
        incoming_mortar_targets(tank,6)) return drive;
    for (const Tank& enemy:enemies) {
        if (enemy.role!="scout" || enemy.pos.x<15.5 || enemy.pos.x>18.0 ||
            enemy.pos.y<8.6 || enemy.pos.y>12.7) continue;
        const double eta=std::clamp((tank.pos.x-enemy.pos.x)*4.,0.,12.);
        if (enemy.pos.y+enemy.velocity.y*eta>10.15) continue;
        // A shell crossing the lower road cannot threaten this shelf.
        // Check the actual flight before giving up the top of the pass.
        // A gap of .76 is needed for *both* planned displacements.
        if (enemy.velocity.y<-.12 && enemy.pos.x<tank.pos.x+.9) {
            const Vec shoulder{std::max(15.25,tank.pos.x-.85),8.382};
            if (clear_path(tank.pos,shoulder) && tank.pos.x>15.45) {
                const Vec command=(shoulder-tank.pos).unit();
                double yaw=tank.heading;
                Vec step=tank.pos+drive_step(command,yaw,next_move_speed(tank,boost));
                if (std::none_of(shots.begin(),shots.end(),[&](const Shot& shot) {
                    const Vec d=shot.pos-step;
                    return segment_distance(d,d+shot.dir*4.8)<1.4;
                }) && !incoming_mortar_targets(tank,8) && free_point(step))
                    return command;
            }
        }
        const Vec exit{15.2,8.445};
        if (!clear_path(tank.pos,exit)) continue;
        return steer_flank(tank,exit,drive,boost);
    }
    return drive;
}

}  // namespace zcy
