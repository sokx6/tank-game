#pragma once

#include "../bot.hpp"

namespace zcy {

// Cancelled translations hide a marker's drive input. In addition to a
// stationary hull and a pursuer, test both signs of its current heading.
// Run after route overrides so a selected pass survives to the final action.
inline Vec Bot::escape_visible_contact(const Tank& tank, Vec drive, bool boost,
                                       const Tank* assigned_threat) {
    if (tank.burst || incoming_mortar_targets(tank, 6)) return drive;
    const bool committed = tick < contact_turn_until;
    const Tank* marker = nullptr;
    if (assigned_threat) {
        const double gap = distance(tank.pos, assigned_threat->pos);
        const bool close_threat = assigned_threat->role != "heavy" &&
            gap < 4.2 && (gap < 2.6 || (assigned_threat->reload_known &&
                assigned_threat->reload <= 8)) &&
            clear_shot(tank.pos, assigned_threat->pos) &&
            threatens_sieger(*assigned_threat, tank);
        if (close_threat) marker = assigned_threat;
    } else {
        for (const Tank& enemy : enemies) {
            const double gap = distance(enemy.pos, tank.pos);
            if (enemy.role != "heavy" && gap < 4.2 &&
                (gap < 2.6 || (enemy.reload_known && enemy.reload <= 8)) &&
                clear_shot(tank.pos, enemy.pos) &&
                threatens_sieger(enemy, tank) &&
                (!marker || gap < distance(marker->pos,tank.pos)))
                marker = &enemy;
        }
    }
    if (!marker) { contact_turn_until = -1; return drive; }
    // Begin evasion before contact when a loaded direct-fire tank is in
    // short range. The rollout still rewards retaining a tower lane, so the
    // hull can move off the shot line while its turret keeps attacking.
    const double duel_gap = distance(tank.pos, marker->pos);
    const bool urgent_duel = tank.role == "assault" && duel_gap < 4.2 &&
        threatens_sieger(*marker,tank) &&
        (!marker->reload_known || marker->reload <= std::max(1,tank.reload)+1);
    // A loaded tower lane is worth keeping while the hull can still translate.
    // Once a nearby scout has actually pinned the assault tank for several
    // observations, prioritize opening a path and let the turret keep firing.
    const bool pinned_contact = tank.role == "assault" && marker->role == "scout" &&
        duel_gap < 1.4 && stalled_ticks[tank.id] >= 3;
    if (!committed && stalled_ticks[tank.id] < 3 && !urgent_duel) return drive;
    // In a losing exchange, a turret-width gap to the tower does not
    // justify repeating the same cancelled step until the runner dies.
    if (!urgent_duel && !pinned_contact && plan_tower_shot(tank.pos,false,true).impact) return drive;
    const Vec tower = towers[1-side].pos;
    const double speed = next_move_speed(tank, boost);
    const bool had_tower_lane = tank.role=="assault" &&
        plan_tower_shot(tank.pos,false,true).impact;
    struct Rollout { double value; int blocked, hits; double moved; };
    const auto roll = [&](Vec command, int leg, int model) {
        Vec p = tank.pos, q = marker->pos;
        double yaw = tank.heading, mark_yaw = marker->heading;
        int blocked = 0, marker_blocks = 0, hits = 0;
        std::vector<bool> struck(shots.size(), false);
        double travelled = 0, incoming_risk = 0;
        for (int j=0; j<12; ++j) {
            const Vec input = j < leg ? command : (tower-p).unit();
            Vec next = drive_position(p,drive_step(input,yaw,std::max(2.5,speed-.05625*j)));
            Vec other = q;
            const double rival_speed = std::max(2.5,marker->speed-.05625*(j+1));
            if (model == 1)
                other = drive_position(q,drive_step((p-q).unit(),mark_yaw,rival_speed));
            else if (model >= 2) {
                const Vec heading{std::cos(mark_yaw),std::sin(mark_yaw)};
                other = drive_position(q,heading*(.1*rival_speed*(model==2 ? 1. : -1.)));
            }
            // Match the engine's swept relative-centre test. Both
            // translations are cancelled, while body turns remain applied.
            if (segment_distance(p-q,next-other) < .76-1e-6) {
                next=p;
                other=q;
                ++blocked;
                ++marker_blocks;
            }
            for (const auto* group : {&allies,&enemies})
                for (const Tank& u : *group) {
                    if (u.id==tank.id || u.id==marker->id) continue;
                    const Vec a=u.pos+u.velocity*std::min(j,3);
                    const Vec b=u.pos+u.velocity*std::min(j+1,3);
                    if (segment_distance(p-a,next-b) < .76-1e-6) {
                        next=p;
                        ++blocked;
                    }
                }
            for (size_t i=0;i<shots.size();++i) {
                const Shot& s=shots[i];
                const Vec a=s.pos+s.dir*(1.2*j);
                const Vec b=a+s.dir*1.2;
                if (!struck[i] && segment_distance(a-next,b-next)<.44 && clear_shot(a,next)) {
                    struck[i]=true;
                    ++hits;
                }
            }
            incoming_risk = std::max(incoming_risk,
                tank_incoming_risk(*marker, next, j + 1));
            travelled += distance(next,p);
            p=next;
            q=other;
        }
        const double progress=distance(tank.pos,tower)-distance(p,tower);
        const double separation=std::min(2.5,distance(p,q));
        const bool keeps_tower_lane = tank.role=="assault" &&
            plan_tower_shot(p,false,true,12).impact;
        double value=3.*progress+separation+.5*travelled-1.8*blocked-incoming_risk;
        if (keeps_tower_lane) value+=8.;
        else if (had_tower_lane) value-=16.;
        return Rollout{value,marker_blocks,hits,travelled};
    };
    const auto evaluate = [&](Vec command,int leg) {
        double worst=INF, average=0., moved=0.;
        int blocked=0,hits=0;
        for (int model=0;model<4;++model) {
            const auto r=roll(command,leg,model);
            worst=std::min(worst,r.value);
            average+=r.value*.25;
            // Preserve the worst-case score above, but use expected progress
            // for the escape feasibility test. One aggressive chase model
            // otherwise makes every contact-breaking candidate look immobile.
            moved+=r.moved*.25;
            blocked=std::max(blocked,r.blocked);
            hits=std::max(hits,r.hits);
        }
        return Rollout{.7*worst+.3*average,blocked,hits,moved};
    };
    const auto normal=evaluate(drive,12);
    if (!committed && !pinned_contact && !urgent_duel && normal.blocked<3) return drive;
    Vec best=drive;
    double value=normal.value+.25;
    for (int i=-2;i<24;++i) {
        const Vec candidate=i==-2 ? (tank.pos-marker->pos).unit() :
            i==-1 && committed ? contact_turn :
            Vec{std::cos(i*PI/12),std::sin(i*PI/12)};
        for (int leg : {3,6,10}) {
            const auto r=evaluate(candidate,leg);
            // A clear path is not evidence that it is safe from a shot.
            // Let equally unblocked sidesteps compete on exposure and gap.
            if (r.hits>normal.hits || r.moved<.5 || r.blocked>normal.blocked) continue;
            const double score=r.value+(committed ? .8*dot(candidate,contact_turn) : 0.);
            if (score>value) { value=score; best=candidate; }
        }
    }
    if (pinned_contact && normal.blocked>=3) {
        // At bumper contact the opponent can cancel every candidate
        // in one of the four models. Try the shoulder that advances
        // against the most plausible headings, then observe again.
        double gain=-INF;
        Vec escape=drive;
        for (int i=0;i<24;++i) {
            const Vec command{std::cos(i*PI/12),std::sin(i*PI/12)};
            for (int leg : {3,5,7}) {
                const auto candidate=evaluate(command,leg);
                if (candidate.moved < normal.moved+.35) continue;
                const double score=candidate.value+2.0*candidate.moved;
                if (score>gain) { gain=score; escape=command; }
            }
        }
        if (gain>-INF) best=escape;
    }
    if (pinned_contact && normal.blocked>=3 && distance(best,drive)>.05)
        contact_escape_tick=tick;
    if (distance(best,drive)>.05) {
        contact_turn=best;
        contact_turn_until=tick+3;
    }
    return best;
}

// On a head-on approach, steer past the marker before both hulls stop.
// Compare a stationary opponent with one that keeps its current velocity.
inline Vec Bot::run_shoulder(const Tank& tank, Vec drive, bool boost) const {
    const Tower& tower = towers[1-side];
    if (tick < 32 || tick > 218 || tower.locks < 1 || incoming_mortar_targets(tank, 7) ||
        plan_tower_shot(tank.pos,false,true).impact) return drive;
    // Start a wider turn on exposed approaches. On a narrow lane start
    // closer to contact to avoid leaving the approach prematurely.
    const bool bridge = field_name == u8"云端·悬空平台";
    const bool roof = field_name == u8"光谷·屋顶花园";
    const bool print = field_name == u8"拓竹·打印工坊";
    const bool grass = field_name == u8"喻园·折线草廊";
    const bool grove = field_name == u8"喻家山·梧桐道";
    const bool lake = field_name == u8"东九·湖光";
    const bool wire = field_name == u8"拓竹·线材料仓";
    if ((side && (lake || grove || field_name == u8"拓竹·双闸货站" ||
                  field_name == u8"珞喻·雨夜车站")) || (wire && !side) ||
        field_name == u8"青年园·月下回廊") return drive;
    const bool wide = lake || roof || (side && (print || wire));
    const bool tight_turn = grass || (side && (bridge || print || wire));
    const Tank* marker = nullptr;
    for (const auto& foe : enemies) {
        if (foe.role != "scout" || distance(tank.pos,foe.pos) > (wide ? 5.5 : 3.2) ||
            !clear_shot(tank.pos,foe.pos)) continue;
        marker = &foe;
    }
    if (!marker) return drive;
    const double gap = distance(tank.pos,tower.pos);
    const Vec toward = (tower.pos-tank.pos).unit();
    const int horizon = tight_turn ? 6 : 9;
    const auto evaluate = [&](Vec cmd) {
        Vec pos = tank.pos;
        double yaw = tank.heading;
        double cost = 0.;
        double clearance = 4.;
        for (int t = 0; t < horizon; ++t) {
            const Vec next = drive_position(pos,drive_step(cmd,yaw,next_move_speed(tank,boost)));
            for (const Shot& shot : shots) {
                Vec q = shot.pos + shot.dir*(t*1.2);
                if (segment_distance(q-pos,q+shot.dir*1.2-next)<.6) cost += 24.;
            }
            for (const auto* group : {&allies,&enemies}) {
                for (const auto& car : *group) {
                    if (car.id == tank.id) continue;
                    Vec start = car.pos + car.velocity * t;
                    const double sep = std::min(segment_distance(pos-start,next-start-car.velocity),
                                                segment_distance(pos-car.pos,next-car.pos));
                    if (sep < .765) cost += 3.;
                    if (car.id == marker->id && t >= 2) clearance = std::min(clearance,sep);
                }
            }
            pos = next;
        }
        const double gain = gap-distance(pos,tower.pos);
        const double lane = plan_tower_shot(pos,false,true).impact ? 3. : 0.;
        return gain * 2. + lane + clearance*(grove ? .55 : 1.75) - cost;
    };
    Vec best = drive;
    double score = evaluate(drive) + .35;
    for (int i = -8; i <= 8; ++i) {
        const double angle = i * PI / 12.;
        const Vec cmd = toward * std::cos(angle) + Vec{-toward.y,toward.x} * std::sin(angle);
        const double value = evaluate(cmd);
        if (value > score) { best = cmd; score = value; }
    }
    return best;
}

// Use the open side of the approach to get past the scout. Check for
// a tower shot half way through the turn as well as at the end.
// A car that has not changed course in four ticks may still stop at
// the corner, so don't extrapolate through it for the entire rollout.
inline Vec Bot::keep_lane(const Tank& tank, Vec drive, bool boost) const {
    const Tower& tower = towers[1-side];
    if (tick < 28 || tick > 205 || !tower.locks) return drive;
    struct Turn { double radius; int steps; double sight; double flank; };
    const auto route = [&]() -> Turn {
        if (!side) {
            if (field_name == u8"喻家山·梧桐道" || field_name == u8"拓竹·线材料仓" ||
                field_name == u8"喻园·折线草廊") return {7.5, 7, 2., 1.};
            if (field_name == u8"青年园·月下回廊" || field_name == u8"拓竹·打印工坊")
                return {7.5, 12, 2., -1.};
            if (field_name == u8"东九·湖光") return {7.5, 12, 5., 1.};
            if (field_name == u8"光谷·屋顶花园") return {4.4, 12, 2., 1.};
            if (field_name == u8"拓竹·双闸货站") return {4.4, 7, 5., -1.};
        } else {
            if (field_name == u8"拓竹·打印工坊") return {7.5, 7, 2., 1.};
            if (field_name == u8"云端·悬空平台") return {4.4, 7, 5., 1.};
            if (field_name == u8"拓竹·双闸货站" || field_name == u8"喻园·折线草廊")
                return {7.5, 12, 2., -1.};
        }
        if (field_name == u8"珞喻·雨夜车站") return {7.5, 7, 2., -1.};
        return {};
    }();
    if (!route.steps || incoming_mortar_targets(tank, 6) ||
        plan_tower_shot(tank.pos, false, true).impact) return drive;
    const Tank* guard = nullptr;
    for (const Tank& foe : enemies)
        if (foe.role == "scout" && distance(tank.pos, foe.pos) <= route.radius)
            guard = &foe;
    if (!guard) return drive;

    const Vec forward = (tower.pos - tank.pos).unit();
    const Vec tangent{-forward.y, forward.x};
    const double initial = distance(tower.pos, tank.pos);
    const double speed = next_move_speed(tank, boost);
    const auto score = [&](Vec cmd) {
        double yaw = tank.heading;
        Vec pos = tank.pos;
        double danger = 0., lane = 0., room = 4.;
        for (int t = 0; t < route.steps; ++t) {
            const Vec next = drive_position(pos, drive_step(cmd, yaw, speed));
            for (const Shot& bullet : shots) {
                const Vec b = bullet.pos + bullet.dir * (1.2*t);
                if (segment_distance(b-pos, b+bullet.dir*1.2-next) < .6) danger += 28.;
            }
            for (const auto* cars : {&allies, &enemies}) {
                for (const Tank& other : *cars) {
                    if (other.id == tank.id) continue;
                    const Vec center = other.pos + other.velocity * std::min(t, 4);
                    const Vec motion = t < 4 ? other.velocity : Vec{};
                    const double gap = segment_distance(pos-center, next-center-motion);
                    if (gap < .77) danger += 4.;
                    if (other.id == guard->id && t >= 2) room = std::min(room, gap);
                }
            }
            pos = next;
            if ((t == route.steps/2 || t == route.steps-1) && plan_tower_shot(pos,false,true).impact)
                lane += route.sight;
        }
        const double flank = dot(tangent, pos-tank.pos) * route.flank;
        return 2.4*(initial-distance(tower.pos,pos)) + lane - danger + room*.8 + flank*1.65;
    };
    Vec best = drive;
    double value = score(best) + .3;
    for (int i = -6; i <= 6; ++i) {
        const Vec cmd = forward * std::cos(i*PI/12) + tangent * std::sin(i*PI/12);
        const double v = score(cmd);
        if (v > value) { value = v; best = cmd; }
    }
    return best;
}

}  // namespace zcy

namespace zcy {

// Test the whole turn against a scout that can keep steering. A fixed
// extrapolation misses the second contact when the scout follows a bend.
inline Vec Bot::pass_pursuer(const Tank& tank, Vec drive, bool& boost) const {
    const auto& tower = towers[1-side];
    if (tick < 28 || tick > 176 || !tower.locks || incoming_mortar_targets(tank,6) ||
        plan_tower_shot(tank.pos,false,true).impact) return drive;
    const Tank* guard = nullptr;
    for (const Tank& other : enemies)
        if (other.role == "scout" && other.hp > 0 && distance(tank.pos,other.pos) < 6.4)
            guard = &other;
    if (!guard) return drive;
    const Vec front = ((tower.pos - tank.pos).unit() + drive.unit()*.85).unit();
    const Vec across{-front.y,front.x};
    const Vec offset = guard->pos - tank.pos;
    if (dot(offset,front) < -1.5 || !clear_path(tank.pos,guard->pos)) return drive;
    // Leave a clean crossing alone. Test relative closing speed, not
    // just range, to avoid steering into the other fork of the route.
    const Vec relative = guard->velocity - drive.unit() * (.1 * next_move_speed(tank,boost));
    const bool blind_turn = side && (field_name == u8"拓竹·打印工坊" ||
        field_name == u8"东九·湖光" || field_name == u8"拓竹·双闸货站" ||
        field_name == u8"喻家山·梧桐道" || field_name == u8"拓竹·线材料仓" ||
        field_name == u8"珞喻·雨夜车站");
    const double horizon = blind_turn ? 9. : 6.;
    if (offset.length() > (blind_turn ? 2. : 1.45) &&
        segment_distance(offset, offset+relative*horizon) > (blind_turn ? 1.45 : .94)) return drive;
    const bool sprint = boost || (tank.boost_cooldown <= 1 && offset.length() < 2.6);
    const double pace = next_move_speed(tank,sprint);
    const double range = distance(tank.pos,tower.pos);
    auto rollout = [&](Vec command, bool cut) {
        Vec pos = tank.pos, hunter = guard->pos;
        double yaw = tank.heading, pursuit = guard->heading;
        double cost = 0., sight = 0.;
        for (int t = 0; t < 11; ++t) {
            const Vec step = drive_step(command, yaw, std::max(2.5,pace-.05625*t));
            Vec dest = drive_position(pos,step);
            const Vec goal = pos + (cut ? front * 1.25 : Vec{});
            Vec chase = drive_step((goal-hunter).unit(), pursuit, std::max(2.5,guard->speed-.05625*t));
            Vec block = drive_position(hunter,chase);
            const double gap = segment_distance(pos-hunter,dest-block);
            if (gap < .765 && dot(dest-pos,hunter-pos) > 0.) {
                dest = pos;
                cost += 1.8;
            }
            if (distance(block,dest) < .765) block = hunter;
            cost += .46*std::max(0.,1.65-distance(dest,block));
            for (const Shot& shot : shots) {
                Vec b = shot.pos + shot.dir*(1.2*t);
                if (segment_distance(b-pos,b+shot.dir*1.2-dest) < .6) cost += 32.;
            }
            for (const auto* cars : {&allies,&enemies})
                for (const Tank& car : *cars) {
                    if (car.id == tank.id || car.id == guard->id) continue;
                    Vec c = car.pos + car.velocity*std::min(t,4);
                    if (segment_distance(pos-c,dest-c) < .77) cost += 3.;
                }
            pos = dest;
            hunter = block;
            if ((t == 5 || t == 10) && plan_tower_shot(pos,false,true).impact) sight += 4.;
        }
        return 2.*(range-distance(pos,tower.pos)) + sight - cost +
               std::min(2.,distance(pos,hunter)) + 2.4*dot(pos-tank.pos,drive);
    };
    auto score = [&](Vec cmd) {
        double a = rollout(cmd,false), b = rollout(cmd,true);
        return .65*std::min(a,b) + .35*std::max(a,b);
    };
    Vec best = drive;
    double value = score(drive) + .55;
    for (int i = -7; i <= 7; ++i) {
        const double angle = i*PI/12.;
        const Vec cmd = front*std::cos(angle)+across*std::sin(angle);
        const double v = score(cmd);
        if (v > value) { best = cmd; value = v; }
    }
    boost = sprint;
    return best;
}

}  // namespace zcy
