#pragma once

#include "../bot.hpp"

namespace zcy {

// A runner in the narrow outer lane can shoot past the long wall.
// Reach the gap before it disappears behind it.
inline ScoutCover Bot::intercept_top_exit(const Tank& scout) {
    if (side!=0 || field_name!=u8"拓竹·线材料仓" || tick<42 || tick>120 ||
        scout.pos.y>8. || scout.pos.x<10. || scout.pos.x>18.5 ||
        scout.hp<=32 || incoming_mortar_targets(scout,6)) return {};
    for (const auto& foe:enemies) {
        if (foe.role!="assault" || foe.hp<90 || foe.pos.y>4.87 || foe.pos.x>22. ||
            foe.pos.x<9. || foe.velocity.x>.06) continue;
        // The lower corner at (15,6) blocks a straight diagonal.
        for (const Vec q:{Vec{10.37,4.36},Vec{15.54,4.45},Vec{15.61,6.53}}) {
            if (!clear_path(scout.pos,q) || distance(scout.pos,q)<.1) continue;
            support_step=tick;
            support_bend=q;
            return {&foe,q};
        }
    }
    return {};
}

// Commit to the outer opening before the scout arrives at the fork.
inline Vec Bot::spool_pass(const Tank& runner, Vec drive, bool boost) {
    const Vec p=runner.pos;
    if (side!=1 || field_name!=u8"拓竹·线材料仓" || tick<42 ||
        p.y>8.2 || p.x<9.4 || runner.hp<=16) return drive;
    // Both allies have already crossed. On respawn enter the firing
    // lane at its east end instead of turning into oncoming traffic
    // through the middle of the divider.
    // A later respawn cannot reach this lane in time. Stay in the
    // inner passage to intercept the opposing runner in that case.
    if (p.x>28. && tick>180 && towers[0].locks==1 && towers[0].hp<=130. &&
        runner.hp>=76 && std::count_if(allies.begin(),allies.end(),[](const Tank& a){
            return a.role!="assault" && a.pos.x<18. && a.pos.y>10.;
        })==2) upper_return_until=tick+90;
    if (tick<=upper_return_until && p.x>10.1 && runner.hp>32) {
        for (const Vec q:{Vec{9.56,4.46},Vec{15.46,4.45},Vec{20.41,4.45},
                          Vec{26.46,4.46},Vec{27.44,5.34}}) {
            if (q.x<p.x-.06 && clear_path(p,q))
                return safe_mortar_steer(runner,q,drive,boost);
        }
    }
    if (!towers[0].locks && p.x<21. && runner.hp>48 &&
        std::count_if(allies.begin(),allies.end(),[](const Tank& a){
            return a.role!="assault" && a.pos.x<13.;
        })==2) {
        // In a tied race, use the high road while the second runner
        // is still behind the divider, clear of the incoming fire.
        // Look past the corner before reaching it. Stopping on the
        // waypoint to turn by 90 degrees burns the opening of the boost.
        for (const Vec q:{Vec{9.56,4.48},Vec{15.45,4.43},Vec{18.18,4.48},
                          Vec{19.48,4.45},Vec{20.46,6.47}}) {
            if (q.x<p.x-.06 && clear_path(p,q))
                return safe_mortar_steer(runner,q,drive,boost);
        }
        return drive;
    }
    if (tick>98 || towers[0].locks<3) return drive;
    if (tick>spool_pass_until) {
        if (tick>59 || p.x<19.15 || p.x>21.65 ||
            std::none_of(enemies.begin(),enemies.end(),[](const Tank& e){
                return e.role=="assault" && e.pos.y<8.2;
            })) return drive;
        for (const auto& e:enemies)
            if (e.role=="scout" && e.pos.y>6.2 && e.pos.y<8.2 &&
                e.pos.x>11. && e.pos.x<16. && e.velocity.x>.05)
                spool_pass_until=tick+42;
        if (tick>spool_pass_until) return drive;
    }
    for (const Vec q:{Vec{9.55,4.46},Vec{15.46,4.48},Vec{17.96,4.5},
                      Vec{19.36,4.71},Vec{20.44,6.56}}) {
        if (q.x>p.x-.05 || !clear_path(p,q)) continue;
        return safe_mortar_steer(runner,q,drive,boost);
    }
    return drive;
}

// A scout returning from the other lane has to arrive before the
// penultimate volley. A direct approach can save a full reload.
inline bool Bot::support_far_pair(const Tank& scout, Vec& point) {
    const bool garden=side==0 && field_name==u8"光谷·屋顶花园";
    const bool grove=side==1 && field_name==u8"喻家山·梧桐道";
    const bool grass=side==1 && field_name==u8"喻园·折线草廊";
    if ((!garden && !grove && !grass) || scout.hp<=32 || incoming_mortar_targets(scout,6) ||
        towers[1-side].locks==0) return false;
    const Vec p=scout.pos;
    // From the north-side fight, the outside road to the lower lip
    // is two reloads longer. Follow the wounded runner over the gap.
    if (garden && p.y<9. && p.x>15.3 && p.x<24.6 && tick<=195 &&
        towers[1].locks>=2) {
        if (tick>far_support_until && tick>=108 &&
            std::any_of(allies.begin(),allies.end(),[](const Tank& a) {
                return a.role=="assault" && a.pos.x>20. && a.pos.y<11. && a.hp<=52;
            })) far_support_until=tick+60;
        if (tick<=far_support_until) {
            if (plan_tower_shot(p,false,true).impact) {
                point=p;
                return true;
            }
            for (const Vec q:{Vec{24.4,7.61},Vec{22.5,7.47},Vec{20.46,6.47}}) {
                if (q.x<p.x+.1 || !clear_path(p,q) || enemy_blocks_path(scout,q)) continue;
                point=support_bend=q;
                support_step=tick;
                return true;
            }
        }
    }
    // On the north road it takes longer to cross to a southern duel
    // than to reach the tower. Commit when both enemy guns have gone
    // south, or when their runner has been driven back past the bend.
    if (grove && tick>far_support_until && tick>=48 && tick<130 &&
        p.x>=16. && p.x<22.6 && p.y<9.5 && towers[0].locks==3) {
        bool southGun=false, southRunner=false, passed=false, northGuard=false;
        for (const auto& e:enemies) {
            if (e.pos.y<9.5 && e.pos.x<=p.x+1.) northGuard=true;
            if (e.role=="heavy" && e.pos.y>15.) southGun=true;
            if (e.role=="assault") {
                southRunner=e.pos.y>15.;
                passed=e.pos.x>p.x+1. && e.pos.y<9. && e.hp<=32 &&
                    e.velocity.x>.08;
            }
        }
        const bool column=tick<=56 && !northGuard &&
            std::any_of(allies.begin(),allies.end(),[](const Tank& u){
                return u.role=="assault" && u.pos.y<10.;
            });
        if (((southGun && southRunner) || passed || column) &&
            std::any_of(allies.begin(),allies.end(),[&](const Tank& ally) {
                return ally.role=="heavy" && ally.pos.y<10. && ally.pos.x<p.x;
            })) far_support_until=tick+78;
    }
    if (tick>far_support_until) {
        if (towers[1-side].locks!=2 || tick>174 ||
            std::none_of(allies.begin(),allies.end(),[&](const Tank& unit){
                return unit.role=="heavy" && distance(unit.pos,towers[1-side].pos)<10.;
            })) return false;
        if (grass) {
            // After screening the home bend, relieve a damaged runner.
            // Don't abandon a one-shot kill or let a runner through.
            if (p.x<17. || p.x>22. || p.y>10.7 || tick<135 ||
                std::any_of(allies.begin(),allies.end(),[](const Tank& a){
                    return a.role=="assault" && a.hp>32.;
                })) return false;
            for (const auto& e:enemies)
                if ((e.role=="assault" && e.pos.x>p.x-1.) ||
                    (e.hp<=16. && distance(p,e.pos)<4.)) return false;
        } else if (garden) {
            if (p.x<12. || p.x>16. || p.y<10.2 || p.y>15. ||
                towers[0].hp>225.) return false;
            for (const auto& foe:enemies)
                if (foe.hp<=32. && distance(p,foe.pos)<4.) return false;
        } else {
            if (p.y>10. || p.x<16. || p.x>24. ||
                std::any_of(enemies.begin(),enemies.end(),[](const Tank& u){
                    return u.role=="assault" && u.pos.y<11.;
                })) return false;
        }
        far_support_until=tick+68;
    }
    if (plan_tower_shot(p,false,true).impact) {
        point=p;
        return true;
    }
    const auto advance=[&](Vec next){
        if (distance(p,next)<.12 || !clear_path(p,next) || enemy_blocks_path(scout,next))
            return false;
        support_bend=point=next;
        support_step=tick;
        return true;
    };
    if (grass) {
        for (const Vec q:{Vec{9.62,8.51},Vec{12.65,8.5},Vec{16.45,8.41},
                          Vec{18.52,8.89}})
            if (q.x<p.x && advance(q)) return true;
    } else if (garden) {
        for (const Vec q:{Vec{21.25,18.86},Vec{18.48,18.25},Vec{15.46,17.66},
                          Vec{14.66,15.44},Vec{14.51,12.41}})
            if (q.x>p.x-.2 && advance(q)) return true;
    } else {
        if (tick<94 && p.x>14.6 && p.y<8.) {
            for (const Vec q:{Vec{14.48,4.51},Vec{17.54,5.25},Vec{20.48,6.43}})
                if (q.x<p.x && advance(q)) return true;
        }
        for (const Vec q:{Vec{10.62,8.65},Vec{14.52,8.27},Vec{16.55,5.92},
                          Vec{19.6,5.28},Vec{20.65,6.47}})
            if (q.x<p.x+.1 && advance(q)) return true;
    }
    return false;
}

inline Vec Bot::roof_relay(const Tank& runner, Vec drive, bool boost) {
    if (side!=0 || field_name!=u8"光谷·屋顶花园" || runner.hp<=24) return drive;
    const Vec p=runner.pos;
    const auto& target=towers[1];
    // When both scouts meet at the north bridge the runner must
    // choose the free shoulder before its first collision.
    if (target.locks==3 && p.x>12. && p.x<19.2 && p.y<6.8 &&
        tick<95 && std::any_of(enemies.begin(),enemies.end(),[&](const Tank& e){
            return e.role=="scout" && e.pos.y>5.5 && e.pos.y<7.6 && e.pos.x<22. &&
                   e.pos.x>p.x-1. && e.velocity.x<.02;
        })) {
        for (const Vec q : {Vec{15.56,4.56},Vec{17.34,4.58},Vec{18.44,5.51},Vec{19.56,5.53}})
            if (p.x<q.x-.06 && clear_path(p,q))
                return safe_mortar_steer(runner,q,drive,boost);
    }
    if (target.locks==3 && p.x>20. && p.x<26.3 && p.y<8. &&
        p.y>5.3 && tick<121 && !plan_tower_shot(p,false,true).impact &&
        std::none_of(enemies.begin(),enemies.end(),[&](const Tank& foe){
            return foe.pos.x>p.x-.8 && foe.pos.y<10.;
        })) {
        // The wall at x=26 hides the tower. Clear its upper corner
        // before stopping to shoot back along a lane we have passed.
        for (const Vec q : {Vec{27.59,7.67},Vec{24.43,7.55},Vec{23.54,7.45}})
            if (p.x<q.x && clear_path(p,q))
                return safe_mortar_steer(runner,q,drive,boost);
    }
    // After firing across the garden, use the reload to close in.
    // Waiting outside the pulse costs several ticks on every follow-up.
    if (target.locks==1 || target.locks==2) {
        if (p.x<20. || p.x>26.7 || p.y<14.4 || p.y>20.6 ||
            target.shield>10 || (target.shield && runner.reload<2)) return drive;
        for (const auto& foe:enemies)
            if (distance(foe.pos,p)<5.) return drive;
        const Vec goal{26.68,14.98};
        if (!plan_tower_shot(p,false,true).impact || !clear_path(p,goal)) return drive;
        return safe_mortar_steer(runner,goal,drive,boost);
    }
    if (target.locks!=3 || tick<38 || tick>105 || p.x>21.5) return drive;
    // Both guards are south of the void. Follow behind our mortar
    // instead of meeting two guns on the outside of the bend.
    if (tick>roof_center_until) {
        if (p.x>13.1 || p.y<14. || tick>65) return drive;
        bool lower=false;
        for (const auto& foe:enemies) {
            if (foe.role=="heavy") continue;
            if (foe.pos.y<15.3) return drive;
            if (foe.role=="assault" && foe.pos.y>17.5) lower=true;
        }
        if (!lower) return drive;
        roof_center_until=tick+57;
    }
    for (const Vec q:{Vec{21.28,11.84},Vec{15.21,11.89},
                     Vec{12.46,12.1},Vec{12.48,15.6}}) {
        if (q.x<p.x-.4 || distance(p,q)<.13 || !clear_path(p,q)) continue;
        return safe_mortar_steer(runner,q,drive,boost);
    }
    return drive;
}

inline Vec Bot::print_exit(const Tank& heavy, Vec drive, bool boost) {
    const Vec p=heavy.pos;
    if (side!=0 || field_name!=u8"拓竹·打印工坊" || tick<50 || tick>108 ||
        towers[1].locks!=3 || p.x<15.2 || p.x>21.7 || p.y>14.55) return drive;
    // Two guards can cap both ends of the L. Use the western edge
    // before entering it and cross above the divider behind our runner.
    if (tick<=print_north_until || (p.x<17.7 && p.y>=12.4 &&
        std::any_of(enemies.begin(),enemies.end(),[](const Tank& e) {
            return e.role=="scout" && e.pos.y>10. && e.pos.y<13.5 && e.pos.x<21.;
        }) && std::any_of(enemies.begin(),enemies.end(),[](const Tank& e) {
            return e.role=="assault" && e.pos.y>13. && e.pos.y<16.3 && e.pos.x<21.;
        }))) {
        if (tick>print_north_until) print_north_until=tick+48;
        for (const Vec q:{Vec{23.86,11.53},Vec{18.5,11.52},Vec{17.53,11.52},
                          Vec{17.5,12.53},Vec{15.52,12.61}}) {
            if (q.x<p.x-.2 || q.y>p.y+.06 || !clear_path(p,q)) continue;
            return safe_mortar_steer(heavy,q,drive,boost);
        }
        return drive;
    }
    // If the upper exit is blocked, clear the south end of the L.
    if (tick>print_exit_until) {
        if (p.x<18.38 || p.y<12.3) return drive;
        for (const auto& e:enemies)
            if (e.role=="scout" && e.pos.x>=17.1 && e.pos.x<20.4 &&
                e.pos.y>10.7 && e.pos.y<13.6 && distance(p,e.pos)<1.45)
                print_exit_until=tick+32;
        if (tick>print_exit_until) return drive;
    }
    for (const Vec q:{Vec{21.5,14.5},Vec{18.56,14.54}}) {
        if (q.x<p.x-.4 || !clear_path(p,q)) continue;
        return safe_mortar_steer(heavy,q,drive,boost);
    }
    return drive;
}

inline Vec Bot::gate_upper(const Tank& runner, Vec drive, bool boost) {
    const Vec p=runner.pos;
    if (field_name!=u8"拓竹·双闸货站" || tick<42 || tick>90 ||
        !covers.empty()) return drive;
    if (side==0) {
        // Both guards are committed below the breach. Take the upper
        // half while the scout and mortar hold the middle and bottom.
        if (p.x<12. || p.x>22. || p.y<7.5 || p.y>11.3 || runner.hp<=32)
            return drive;
        int below=0;
        for (const auto& e:enemies) {
            if (e.pos.x>p.x-.6 && e.pos.x<21. && e.pos.y>9. && e.pos.y<11.7)
                return drive;
            if (e.role!="heavy" && e.pos.y>=12.6) ++below;
        }
        if (tick>gate_upper_until) {
            if (tick>59 || below<2 || p.x>16.) return drive;
            gate_upper_until=tick+38;
        }
        for (const Vec q:{Vec{23.5,9.46},Vec{20.35,10.55},Vec{16.52,10.56}})
            if (q.x>p.x+.1 && clear_path(p,q))
                return safe_mortar_steer(runner,q,drive,boost);
        return drive;
    }
    if (p.x<15.7 || p.y<9.5 || p.y>12.46) return drive;
    // When the two scouts cross, the enemy scout takes our upper
    // lane. Cut behind its hull before the mortar reaches the slot.
    if (tick>gate_yield_until && p.x<20. && p.x>18.6 && p.y<11.3) {
        for (const auto& e:enemies)
            if (e.role=="scout" && e.pos.x<p.x && e.pos.x>p.x-2.2 &&
                e.pos.y>10.1 && e.pos.y<11.55 && e.velocity.y<-.06)
                gate_yield_until=tick+23;
    }
    if (tick<=gate_yield_until) {
        Vec q=p.y<11.72 && p.x>18.4 ? Vec{19.3,11.95} : Vec{15.52,11.91};
        return safe_mortar_steer(runner,q,drive,boost);
    }
    if (p.y>11.23) return drive;
    if (tick>gate_upper_until) {
        if (p.x>21.75 || p.x<19.5) return drive;
        bool occupied=false;
        for (const auto& e:enemies) {
            if (e.pos.x>15. && e.pos.y<11.23 && e.pos.y>9.5) return drive;
            if (e.role=="scout" && e.pos.x>15. && e.pos.y>=11.23 &&
                e.pos.y<12.5 && e.velocity.x>.07) occupied=true;
        }
        if (!occupied) return drive;
        gate_upper_until=tick+26;
    }
    const Vec exit{15.58,10.48};
    return safe_mortar_steer(runner,clear_path(p,exit) ? exit :
                             Vec{19.55,10.46},drive,boost);
}

}  // namespace zcy
