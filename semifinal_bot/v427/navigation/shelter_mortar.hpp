#pragma once

#include "../bot.hpp"

namespace zcy {

// Coming back after the first lock, stay below the north partition.
// The one-cell gap borders the void. Enter it straight, without cutting
// the east corner or turning into a runner parked in the grass.
inline Vec Bot::moon_return(const Tank& tank, Vec drive, bool boost) {
    if (side!=1 || field_name!=u8"青年园·月下回廊" ||
        towers[0].locks>=3 || towers[0].locks==0) return drive;
    const Vec p=tank.pos;
    if (tick>moon_return_until) {
        if (p.x<27.5 || p.x>29.5 || p.y<8.35 || p.y>9.3 ||
            !std::any_of(allies.begin(),allies.end(),[](const Tank& a){
                return a.role!="heavy" && a.pos.x<12.;
            })) return drive;
        moon_return_until=tick+68;
    }
    if (p.x<15.9 || p.y<7.24 || p.y>9.75) return drive;
    constexpr Vec path[]={{15.74,8.75},{18.44,8.58},{19.3,7.5},
                          {22.49,7.5},{23.47,8.49},{26.43,8.53}};
    for (const Vec& q:path) {
        if (q.x>p.x-.08 || !clear_path(p,q)) continue;
        return safe_mortar_steer(tank,q,drive,boost);
    }
    return drive;
}

// Keep a wall between a pursuer and the mortar during the long reload.
// Use the side of the wall opposite the incoming direct-fire vehicles.
inline Vec Bot::shelter_mortar(const Tank& tank, Vec drive, bool boost) {
    // At the roof's western tower a guard can follow a mortar along
    // the top of the divider. Round its west end during the shield,
    // keeping the wall between their direct gun and our reload.
    if (side==1 && field_name==u8"光谷·屋顶花园" && tick<225 &&
        tank.pos.x<10. && tank.pos.x>6. && tank.pos.y<13. &&
        !incoming_mortar_targets(tank,7)) {
        if (tick>shutter_until && towers[0].locks>=2 && tank.pos.y>7.6 && tank.pos.y<10. &&
            towers[0].hp<=245. && std::any_of(enemies.begin(),enemies.end(),
            [&](const Tank& u) {
                return u.role=="scout" && u.pos.y<12. && u.pos.x>10. &&
                    u.pos.x<tank.pos.x+6. && u.velocity.x<-.09;
            })) shutter_until=tick+58;
        if (tick<=shutter_until) {
            for (const Vec q:{Vec{8.25,12.36},Vec{8.32,10.52},Vec{8.37,9.46}})
                if (q.y>tank.pos.y+.04 && clear_path(tank.pos,q))
                    return safe_mortar_steer(tank,q,drive,boost);
        }
    }
    // The north lip of the grove leads into the opposing spawn. When
    // the scout is chasing our runner, drop behind the tower wall
    // before a respawned assault can fire into the mortar's back.
    if (side==1 && field_name==u8"喻家山·梧桐道" && tick<235 &&
        tank.pos.y>=8.7 && tank.pos.y<14. && tank.pos.x>10.35 && tank.pos.x<13. &&
        !incoming_mortar_targets(tank,7)) {
        if (tick>shutter_until && towers[0].locks==3 && towers[0].hp<300 &&
            std::any_of(enemies.begin(),enemies.end(),[&](const Tank& e) {
                return e.role=="scout" && e.pos.y<8. && e.pos.x>tank.pos.x &&
                    e.pos.x<tank.pos.x+5. && e.velocity.x<-.08;
            })) shutter_until=tick+100;
        if (tick<=shutter_until) {
            const Vec post{11.52,12.34};
            if (distance(tank.pos,post)<.1 && shots.empty()) return {};
            return safe_mortar_steer(tank,post,drive,boost);
        }
    }
    const bool store=side==1 && field_name==u8"拓竹·线材料仓";
    const bool grass=side==0 && field_name==u8"喻园·折线草廊";
    const bool platform=side==1 && field_name==u8"云端·悬空平台";
    if ((!store && !grass && !platform) || incoming_mortar_targets(tank,7)) return drive;
    const Tower& tower=towers[1-side];
    const Vec p=tank.pos;
    if (grass && tower.locks>=2 && p.x>=12. && p.x<21. && p.y>12. &&
        p.y<17. && tank.hp>16.) {
        // A runner emerging from the grass can pin a mortar in the
        // narrow gap just below the long wall. Pass behind the smaller
        // divider and rejoin the scout on the open side.
        if (tick>shutter_until && p.x<16.65 &&
            std::any_of(enemies.begin(),enemies.end(),[&](const Tank& e) {
                return e.role=="assault" && e.pos.x>=p.x-.6 && e.pos.x<19. &&
                    e.pos.y>=13. && e.pos.y<15.4 && e.hp>32.;
            })) shutter_until=tick+42;
        if (tick<=shutter_until) {
            for (const Vec q:{Vec{21.36,15.63},Vec{17.5,15.84},Vec{15.52,15.52}})
                if (q.x>p.x-.8 && clear_path(p,q))
                    return safe_mortar_steer(tank,q,drive,boost);
        }
    }
    if (platform) {
        // A respawned attacker must go around the L before reaching
        // the mortar. Switch sides of the wall while it is still north.
        if (p.y<9.4 || p.y>15.7 || p.x<8.2 || p.x>13.5) return drive;
        if (tick>shutter_until) {
            if (tower.locks!=1 || p.x>10.6 || p.y<14. || tank.hp<=32.) return drive;
            const bool chased=std::any_of(enemies.begin(),enemies.end(),[](const Tank& e){
                return e.role=="assault" && e.hp>48 && e.pos.x<9. &&
                    e.pos.y>8. && e.pos.y<13.7 && e.velocity.y>.05;
            });
            if (!chased) return drive;
            shutter_until=tick+64;
        }
        for (const Vec q:{Vec{11.12,11.28},Vec{12.51,12.39},Vec{12.52,14.61}})
            if (clear_path(p,q)) return safe_mortar_steer(tank,q,drive,boost);
        return drive;
    }
    if (store) {
        if (p.y<15.28 || p.y>18.1 || p.x<7.8 || p.x>14.9) return drive;
        if (tick>shutter_until) {
            // The runner is down and the scout is approaching along the
            // west face of the long divider. Leave before it turns south.
            if (tower.locks!=3 || tower.hp>240 || p.x>10.4 ||
                std::any_of(allies.begin(),allies.end(),[](const Tank& a){
                    return a.role=="assault" && a.hp>0.;
                })) return drive;
            bool chasing=false;
            for (const auto& e:enemies)
                if (e.role=="scout" && e.pos.x<9. && e.pos.y>9. &&
                    e.pos.y<p.y && e.velocity.y>.08) chasing=true;
            if (!chasing) return drive;
            shutter_until=tick+94;
        }
        const Vec station{13.84,16.7};
        return safe_mortar_steer(tank, clear_path(p,station) ? station :
                                 Vec{11.43,16.66}, drive, boost);
    }
    if (p.x<14.2 || p.x>25.5 || p.y<12.1 || p.y>16.4) return drive;
    if (tick>shutter_until) {
        if (tower.locks!=1 || p.x>19.75 || tank.hp<=48.) return drive;
        bool bottom=false;
        for (const auto& e:enemies)
            if (e.role=="assault" && e.pos.x>p.x && e.pos.x<26.8 &&
                e.pos.y>15.2 && e.pos.y<18.8) bottom=true;
        if (!bottom) return drive;
        shutter_until=tick+80;
    }
    // The lower edge leads directly to the waiting runner. Clear the
    // north corner before heading for the firing position behind it.
    const Vec station{22.64,13.41};
    return safe_mortar_steer(tank, clear_path(p,station) ? station :
                             Vec{20.35,13.42}, drive, boost);
}

}  // namespace zcy
